#pragma once

#include "components/UiAppHost.h"

class GfxRenderer;
class MappedInputManager;

namespace today {

// The English/Español tabs at the top of a Today screen. A tap sends `action` with the
// bible::Language value.
void buildLanguageTabs(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const MappedInputManager& mappedInput,
                       freeink::ui::ActionId action);

}  // namespace today
