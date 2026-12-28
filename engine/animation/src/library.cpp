#include <engine/animation/library.h>
#include <engine/assets/glb.h>
#include <engine/core/file.h>

namespace eng {

const Rig* RigLibrary::find(StringId asset) {
    auto found = rigs_.find(asset.value());
    if (found == rigs_.end()) found = rigs_.emplace(asset.value(), loadGlb(readFile(resolveInside(assets_, asset.text()))).rig).first;
    return found->second ? &*found->second : nullptr;
}

} // namespace eng
