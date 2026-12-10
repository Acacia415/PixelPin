#include "pixelpin/contracts/core_factories.hpp"
#include "pixelpin/fakes/fake_system_and_archive.hpp"

namespace pixelpin::core {

// The shared registry also binds the update factory while the native updater is pending.
std::unique_ptr<contracts::IUpdateCoordinator> createUpdateCoordinator() {
    return std::make_unique<fakes::FakeUpdateCoordinator>();
}

}  // namespace pixelpin::core
