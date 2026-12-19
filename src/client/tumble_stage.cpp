#include "client/camera.h"
#include "client/stage.h"
#include "client/tumble_view.h"
#include "render/shapes.h"
#include "tumble/world.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace client {

namespace {

constexpr int kPhysicsThreads = 3;

class TumbleStage final : public Stage {
public:
    explicit TumbleStage(render::Renderer& renderer)
        : meshes_{
              .cube = renderer.add_mesh(render::cube()),
              .sphere = renderer.add_mesh(render::sphere()),
              .capsule = renderer.add_mesh(
                  render::capsule(tumble::kCharacterRadius, tumble::kCharacterHalfHeight)),
          },
          world_(kPhysicsThreads) {
        world_.build();
    }

    void handle(const SDL_Event& event) override {
        camera_.handle(event);
    }

    void tick() override {
        tick_ += 1;
        world_.step(tick_);
    }

    // What is drawn moves only as the world ticks, and is drawn as the last
    // tick left it: where it was drawn the frame before is kept, for how far
    // it moved since.
    void frame(float /*seconds*/, float /*between*/) override {
        drawn_before_ = std::move(drawn_now_);
        drawn_now_.clear();
        for (const render::Instance& instance :
             tumble_scene(world_, meshes_, camera_, {}).view.solids) {
            drawn_now_.push_back(instance.transform);
        }
    }

    [[nodiscard]] std::vector<render::Pane> panes() const override {
        return {render::Pane{.scene = tumble_scene(world_, meshes_, camera_, drawn_before_)}};
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        return {"physics test"};
    }

private:
    TumbleMeshes meshes_;
    tumble::Runtime runtime_;
    tumble::World world_;
    OrbitCamera camera_;
    std::uint32_t tick_ = 0;
    std::vector<render::Mat4> drawn_now_;
    std::vector<render::Mat4> drawn_before_;
};

} // namespace

std::unique_ptr<Stage> make_tumble_stage(render::Renderer& renderer) {
    return std::make_unique<TumbleStage>(renderer);
}

} // namespace client
