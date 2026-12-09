#include "pixelpin/contracts/core_factories.hpp"
#include "pixelpin/fakes/fake_system_and_archive.hpp"

namespace pixelpin::core {

// The frozen registry binds the three system factories together. Keep the M0 providers
// for the archive and updater until their respective milestones supply a native service.
std::unique_ptr<contracts::IPinArchiveStore> createPinArchiveStore() {
    return std::make_unique<fakes::FakePinArchiveStore>();
}

std::unique_ptr<contracts::IUpdateCoordinator> createUpdateCoordinator() {
    return std::make_unique<fakes::FakeUpdateCoordinator>();
}

}  // namespace pixelpin::core
