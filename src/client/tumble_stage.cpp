#include "client/camera.h"
#include "client/stage.h"
#include "client/tumble_view.h"
#include "render/shapes.h"
#include "tumble/world.h"

#include <cstdint>
#include <memory>
#include <string>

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

    [[nodiscard]] render::Scene scene() const override {
        return tumble_scene(world_, meshes_, camera_);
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
};

} // namespace

std::unique_ptr<Stage> make_tumble_stage(render::Renderer& renderer) {
    return std::make_unique<TumbleStage>(renderer);
}

} // namespace client
