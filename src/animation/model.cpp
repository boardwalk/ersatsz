#include "animation/model.h"

#include "files/files.h"
#include "logging/logging.h"

#include <algorithm>
#include <array>
#include <cgltf.h>
#include <cstdint>
#include <limits>
#include <map>
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/span.h>
#include <string>
#include <utility>

namespace animation {

namespace {

const logging::Tag kLog("animation");

// Bones that are smaller than this in every direction get no box of their own.
constexpr float kSmallestBox = 0.12F; // metres

using LocalPose = std::vector<ozz::math::SoaTransform>;
using JointWeights = std::vector<ozz::math::SimdFloat4>;
using JointsByNode = std::map<const cgltf_node*, std::size_t>;

struct CgltfDeleter {
    void operator()(cgltf_data* data) const {
        cgltf_free(data);
    }
};
using File = std::unique_ptr<cgltf_data, CgltfDeleter>;

struct Box {
    std::size_t joint = 0;
    render::Vec3 middle;
    render::Vec3 half;
};

render::Mat4 make_scaled_box(const Box& box) {
    return render::make_transform(box.middle, {}, box.half);
}

render::Vec3 move_point(const render::Mat4& by, render::Vec3 point) {
    const auto get = [&](int row) {
        return (by.get(0, row) * point.x) + (by.get(1, row) * point.y) +
               (by.get(2, row) * point.z) + by.get(3, row);
    };
    return {get(0), get(1), get(2)};
}

ozz::math::Transform read_rest(const cgltf_node& node) {
    ozz::math::Transform rest = ozz::math::Transform::identity();
    if (node.has_translation != 0) {
        rest.translation = {node.translation[0], node.translation[1], node.translation[2]};
    }
    if (node.has_rotation != 0) {
        rest.rotation = {node.rotation[0], node.rotation[1], node.rotation[2], node.rotation[3]};
    }
    if (node.has_scale != 0) {
        rest.scale = {node.scale[0], node.scale[1], node.scale[2]};
    }
    return rest;
}

// A joint's name is its number in the skin, because ozz changes their order.
ozz::unique_ptr<ozz::animation::Skeleton> build_skeleton(const cgltf_skin& skin) {
    const std::span<cgltf_node* const> joints(skin.joints, skin.joints_count);
    std::map<const cgltf_node*, std::size_t> numbers;
    for (std::size_t i = 0; i < joints.size(); ++i) {
        numbers.emplace(joints[i], i);
    }
    using Joint = ozz::animation::offline::RawSkeleton::Joint;
    ozz::animation::offline::RawSkeleton raw;
    // The lists do not grow once there are pointers into them.
    std::vector<std::pair<const cgltf_node*, Joint*>> pending;
    const auto add_all = [&](const std::vector<const cgltf_node*>& nodes,
                             ozz::animation::offline::RawSkeleton::Joint::Children& into) {
        into.resize(nodes.size());
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            pending.emplace_back(nodes[i], &into[i]);
        }
    };
    std::vector<const cgltf_node*> roots;
    std::ranges::copy_if(joints, std::back_inserter(roots),
                         [&](const cgltf_node* node) { return !numbers.contains(node->parent); });
    add_all(roots, raw.roots);
    while (!pending.empty()) {
        const auto [node, joint] = pending.back();
        pending.pop_back();
        joint->name = std::to_string(numbers.at(node));
        joint->transform = read_rest(*node);
        std::vector<const cgltf_node*> children;
        std::ranges::copy_if(std::span(node->children, node->children_count),
                             std::back_inserter(children),
                             [&](const cgltf_node* child) { return numbers.contains(child); });
        add_all(children, joint->children);
    }
    return ozz::animation::offline::SkeletonBuilder()(raw);
}

// Finds each node's joint in the order of ozz.
JointsByNode find_joints(const cgltf_skin& skin, const ozz::animation::Skeleton& skeleton) {
    JointsByNode joints;
    const std::span<cgltf_node* const> nodes(skin.joints, skin.joints_count);
    const auto names = skeleton.joint_names();
    for (std::size_t i = 0; i < names.size(); ++i) {
        joints.emplace(nodes[std::stoul(names[i])], i);
    }
    return joints;
}

template <typename Key, std::size_t kParts>
void read_keys(const cgltf_animation_sampler& sampler, ozz::vector<Key>& keys) {
    keys.clear();
    keys.reserve(sampler.input->count);
    for (std::size_t i = 0; i < sampler.input->count; ++i) {
        float time = 0.0F;
        std::array<float, kParts> parts{};
        cgltf_accessor_read_float(sampler.input, i, &time, 1);
        cgltf_accessor_read_float(sampler.output, i, parts.data(), parts.size());
        if constexpr (kParts == 4) {
            keys.push_back({.time = time, .value = {parts[0], parts[1], parts[2], parts[3]}});
        } else {
            keys.push_back({.time = time, .value = {parts[0], parts[1], parts[2]}});
        }
    }
}

// Returns null for a clip that ozz or this function cannot use.
ozz::unique_ptr<ozz::animation::Animation> build_clip(const cgltf_animation& clip,
                                                      const JointsByNode& joints) {
    using ozz::animation::offline::RawAnimation;
    RawAnimation raw;
    raw.duration = 0.0F;
    raw.tracks.resize(joints.size());
    // Without keys, a joint stays as it is at rest.
    for (const auto& [node, joint] : joints) {
        const ozz::math::Transform rest = read_rest(*node);
        raw.tracks[joint].translations.push_back({.time = 0.0F, .value = rest.translation});
        raw.tracks[joint].rotations.push_back({.time = 0.0F, .value = rest.rotation});
        raw.tracks[joint].scales.push_back({.time = 0.0F, .value = rest.scale});
    }
    for (const cgltf_animation_channel& channel : std::span(clip.channels, clip.channels_count)) {
        const auto joint = joints.find(channel.target_node);
        const cgltf_animation_sampler& sampler = *channel.sampler;
        if (joint == joints.end() || sampler.input->count == 0) {
            continue;
        }
        if (sampler.interpolation == cgltf_interpolation_type_cubic_spline) {
            return nullptr;
        }
        RawAnimation::JointTrack& track = raw.tracks[joint->second];
        if (channel.target_path == cgltf_animation_path_type_translation) {
            read_keys<RawAnimation::TranslationKey, 3>(sampler, track.translations);
        } else if (channel.target_path == cgltf_animation_path_type_rotation) {
            read_keys<RawAnimation::RotationKey, 4>(sampler, track.rotations);
        } else if (channel.target_path == cgltf_animation_path_type_scale) {
            read_keys<RawAnimation::ScaleKey, 3>(sampler, track.scales);
        }
        float end = 0.0F;
        cgltf_accessor_read_float(sampler.input, sampler.input->count - 1, &end, 1);
        raw.duration = std::max(raw.duration, end);
    }
    return ozz::animation::offline::AnimationBuilder()(raw);
}

// The corners of a set of points.
struct Bounds {
    render::Vec3 low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                     std::numeric_limits<float>::max()};
    render::Vec3 high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                      std::numeric_limits<float>::lowest()};

    void add(render::Vec3 point) {
        low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z)};
        high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z)};
    }
};

// Gives each corner of the mesh to the joint that moves it most.
std::vector<std::vector<render::Vec3>> gather_points(const cgltf_data& file, const cgltf_skin& skin,
                                                     const JointsByNode& joints) {
    std::vector<std::vector<render::Vec3>> points(joints.size());
    for (const cgltf_node& node : std::span(file.nodes, file.nodes_count)) {
        if (node.skin != &skin || node.mesh == nullptr) {
            continue;
        }
        for (const cgltf_primitive& part :
             std::span(node.mesh->primitives, node.mesh->primitives_count)) {
            const cgltf_accessor* places =
                cgltf_find_accessor(&part, cgltf_attribute_type_position, 0);
            const cgltf_accessor* movers =
                cgltf_find_accessor(&part, cgltf_attribute_type_joints, 0);
            const cgltf_accessor* weights =
                cgltf_find_accessor(&part, cgltf_attribute_type_weights, 0);
            if (places == nullptr || movers == nullptr || weights == nullptr) {
                continue;
            }
            for (std::size_t i = 0; i < places->count; ++i) {
                std::array<float, 3> place{};
                std::array<cgltf_uint, 4> four{};
                std::array<float, 4> shares{};
                cgltf_accessor_read_float(places, i, place.data(), place.size());
                cgltf_accessor_read_uint(movers, i, four.data(), four.size());
                cgltf_accessor_read_float(weights, i, shares.data(), shares.size());
                const auto most = std::ranges::max_element(shares) - shares.begin();
                const std::size_t mover = four.at(static_cast<std::size_t>(most));
                if (mover < skin.joints_count) {
                    points[joints.at(std::span(skin.joints, skin.joints_count)[mover])]
                        .emplace_back(place[0], place[1], place[2]);
                }
            }
        }
    }
    return points;
}

// The matrices that move the mesh into the space of each joint.
std::vector<render::Mat4> read_bind_matrices(const cgltf_skin& skin, const JointsByNode& joints) {
    std::vector<render::Mat4> matrices(joints.size());
    for (std::size_t i = 0; i < skin.joints_count; ++i) {
        render::Mat4& matrix = matrices[joints.at(std::span(skin.joints, skin.joints_count)[i])];
        cgltf_accessor_read_float(skin.inverse_bind_matrices, i, matrix.m.data(), matrix.m.size());
    }
    return matrices;
}

std::vector<Box> build_boxes(std::vector<std::vector<render::Vec3>> points,
                             const std::vector<render::Mat4>& bind_matrices,
                             const ozz::animation::Skeleton& skeleton) {
    std::vector<Box> boxes;
    // From the last to the first, so children come before their parents.
    for (std::size_t joint = points.size(); joint-- > 0;) {
        if (points[joint].empty()) {
            continue;
        }
        Bounds bounds;
        for (const render::Vec3& point : points[joint]) {
            bounds.add(move_point(bind_matrices[joint], point));
        }
        const render::Vec3 size = bounds.high - bounds.low;
        const int parent = skeleton.joint_parents()[joint];
        if (parent >= 0 && std::max({size.x, size.y, size.z}) < kSmallestBox) {
            points[static_cast<std::size_t>(parent)].append_range(points[joint]);
            continue;
        }
        boxes.push_back({
            .joint = joint,
            .middle = (bounds.low + bounds.high) * 0.5F,
            .half = size * 0.5F,
        });
    }
    return boxes;
}

render::Mat4 convert_to_render(const ozz::math::Float4x4& from) {
    render::Mat4 to;
    for (std::size_t column = 0; column < 4; ++column) {
        ozz::math::StorePtrU(from.cols[column], &to.m.at(column * 4));
    }
    return to;
}

// Shares each joint out among the layers, from the highest track down.
std::vector<JointWeights> compute_joint_weights(std::span<const Layer> layers,
                                                const ozz::animation::Skeleton& skeleton) {
    const auto joints = static_cast<std::size_t>(skeleton.num_joints());
    const auto groups = static_cast<std::size_t>(skeleton.num_soa_joints());
    const auto parents = skeleton.joint_parents();
    std::vector<JointWeights> weights(layers.size(), JointWeights(groups));
    // Left for this track, and for the ones below it. In groups of four joints.
    std::vector<float> left(groups * 4, 1.0F);
    std::vector<float> left_below = left;
    std::vector<float> shares(groups * 4);
    for (std::size_t i = layers.size(); i-- > 0;) {
        const Layer& layer = layers[i];
        if (i + 1 < layers.size() && layers[i + 1].track != layer.track) {
            left = left_below;
        }
        // Parents come before their children.
        std::vector<bool> is_moved(joints, !layer.above);
        for (std::size_t joint = layer.above.value_or(0); joint < joints; ++joint) {
            const int parent = parents[joint];
            is_moved[joint] = is_moved[joint] || joint == layer.above ||
                              (parent >= 0 && is_moved[static_cast<std::size_t>(parent)]);
            shares[joint] = is_moved[joint] ? left[joint] * layer.weight : 0.0F;
            left_below[joint] = std::max(left_below[joint] - shares[joint], 0.0F);
        }
        std::fill_n(shares.begin(), layer.above.value_or(0), 0.0F);
        for (std::size_t group = 0; group < groups; ++group) {
            weights[i][group] = ozz::math::simd_float4::LoadPtrU(&shares[group * 4]);
        }
    }
    return weights;
}

} // namespace

struct Model::Data {
    ozz::unique_ptr<ozz::animation::Skeleton> skeleton;
    std::map<std::string, std::size_t, std::less<>> clips_by_name;
    std::vector<ozz::unique_ptr<ozz::animation::Animation>> clips;
    std::map<std::string, std::size_t, std::less<>> bones_by_name;
    std::vector<Box> boxes;
    float height = 0.0F;
};

Model::Model(std::unique_ptr<const Data> data) : data_(std::move(data)) {}
Model::~Model() = default;

std::unique_ptr<Model> Model::load(const std::filesystem::path& path) {
    const auto refuse = [&](std::string_view reason) {
        logging::log_error(kLog, "cannot load {}: {}", path.string(), reason);
        return nullptr;
    };
    const std::optional<std::string> bytes = files::read(path);
    if (!bytes) {
        return refuse("the file cannot be read");
    }
    const cgltf_options options{};
    cgltf_data* parsed = nullptr;
    if (cgltf_parse(&options, bytes->data(), bytes->size(), &parsed) != cgltf_result_success) {
        return refuse("it is not a glTF file");
    }
    const File file(parsed);
    if (cgltf_load_buffers(&options, file.get(), nullptr) != cgltf_result_success ||
        cgltf_validate(file.get()) != cgltf_result_success) {
        return refuse("its contents are wrong");
    }
    if (file->skins_count != 1 || file->skins[0].inverse_bind_matrices == nullptr) {
        return refuse("it needs one skin, with its bind matrices");
    }
    const cgltf_skin& skin = file->skins[0];
    auto data = std::make_unique<Data>();
    data->skeleton = build_skeleton(skin);
    if (!data->skeleton) {
        return refuse("its bones cannot be used");
    }
    const JointsByNode joints = find_joints(skin, *data->skeleton);
    for (const auto& [node, joint] : joints) {
        data->bones_by_name.emplace(node->name != nullptr ? node->name : "", joint);
    }
    for (const cgltf_animation& clip : std::span(file->animations, file->animations_count)) {
        ozz::unique_ptr<ozz::animation::Animation> built = build_clip(clip, joints);
        const std::string name = clip.name != nullptr ? clip.name : "";
        if (!built) {
            logging::log_error(kLog, "{}: the clip {} cannot be used", path.string(), name);
            continue;
        }
        data->clips_by_name.emplace(name, data->clips.size());
        data->clips.push_back(std::move(built));
    }
    std::vector<std::vector<render::Vec3>> points = gather_points(*file, skin, joints);
    Bounds bounds;
    for (const std::vector<render::Vec3>& of_joint : points) {
        std::ranges::for_each(of_joint, [&](render::Vec3 point) { bounds.add(point); });
    }
    data->boxes = build_boxes(std::move(points), read_bind_matrices(skin, joints), *data->skeleton);
    if (data->boxes.empty()) {
        return refuse("it has no mesh that its bones move");
    }
    data->height = bounds.high.y;
    return std::unique_ptr<Model>(new Model(std::move(data)));
}

std::optional<std::size_t> Model::find_clip(std::string_view name) const {
    const auto found = data_->clips_by_name.find(name);
    return found != data_->clips_by_name.end() ? std::optional(found->second) : std::nullopt;
}

std::optional<std::size_t> Model::find_bone(std::string_view name) const {
    const auto found = data_->bones_by_name.find(name);
    return found != data_->bones_by_name.end() ? std::optional(found->second) : std::nullopt;
}

float Model::get_clip_seconds(std::size_t clip) const {
    return data_->clips.at(clip)->duration();
}

float Model::get_height() const {
    return data_->height;
}

Pose Model::compute_pose(std::span<const Layer> layers, float scale) const {
    const ozz::animation::Skeleton& skeleton = *data_->skeleton;
    const auto groups = static_cast<std::size_t>(skeleton.num_soa_joints());
    std::vector<LocalPose> poses(layers.size(), LocalPose(groups));
    const std::vector<JointWeights> weights = compute_joint_weights(layers, skeleton);
    std::vector<ozz::animation::BlendingJob::Layer> blended(layers.size());
    ozz::animation::SamplingJob::Context context(skeleton.num_joints());
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const ozz::animation::Animation& clip = *data_->clips.at(layers[i].clip);
        ozz::animation::SamplingJob sampling;
        sampling.animation = &clip;
        sampling.context = &context;
        sampling.ratio = layers[i].seconds / clip.duration();
        sampling.output = ozz::make_span(poses[i]);
        sampling.Run();
        blended[i].transform = ozz::make_span(poses[i]);
        blended[i].weight = 1.0F;
        blended[i].joint_weights = ozz::make_span(weights[i]);
    }
    LocalPose pose(groups);
    ozz::animation::BlendingJob blending;
    blending.layers = ozz::make_span(blended);
    blending.rest_pose = skeleton.joint_rest_poses();
    blending.output = ozz::make_span(pose);
    blending.Run();

    // glTF models face along z.
    const ozz::math::Float4x4 turn = {
        {
            ozz::math::simd_float4::Load(0.0F, 0.0F, -scale, 0.0F),
            ozz::math::simd_float4::Load(0.0F, scale, 0.0F, 0.0F),
            ozz::math::simd_float4::Load(scale, 0.0F, 0.0F, 0.0F),
            ozz::math::simd_float4::Load(0.0F, 0.0F, 0.0F, 1.0F),
        },
    };
    std::vector<ozz::math::Float4x4> matrices(static_cast<std::size_t>(skeleton.num_joints()));
    ozz::animation::LocalToModelJob placing;
    placing.skeleton = &skeleton;
    placing.root = &turn;
    placing.input = ozz::make_span(pose);
    placing.output = ozz::make_span(matrices);
    placing.Run();

    Pose placed;
    placed.boxes.reserve(data_->boxes.size());
    for (const Box& box : data_->boxes) {
        placed.boxes.push_back(convert_to_render(matrices[box.joint]) * make_scaled_box(box));
    }
    const render::Mat4 in_metres =
        render::make_transform({}, {}, {1.0F / scale, 1.0F / scale, 1.0F / scale});
    placed.bones.reserve(matrices.size());
    for (const ozz::math::Float4x4& matrix : matrices) {
        placed.bones.push_back(convert_to_render(matrix) * in_metres);
    }
    return placed;
}

} // namespace animation
