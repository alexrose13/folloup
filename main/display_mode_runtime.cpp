#include "display_mode_runtime.h"

#include <atomic>
#include <cstddef>
#include <iterator>

#include "display_service.h"
#include "esp_log.h"
#include "overlay_runtime.h"

namespace display_mode_runtime {
namespace {

constexpr const char* kTag = "DisplayMode";

struct Option {
    const char* label;
    display_service::RefreshProfile profile;
};
constexpr Option kOptions[] = {
    {"Fast: fewest flashes", display_service::RefreshProfile::kFast},
    {"Balanced", display_service::RefreshProfile::kBalanced},
    {"Crisp: cleanest image", display_service::RefreshProfile::kCrisp},
    {"Experimental: quickest", display_service::RefreshProfile::kExperimental},
};

std::atomic<bool> s_picker_active{false};

}  // namespace

esp_err_t ShowPicker()
{
    epaper_ui::SelectModalState state = {};
    state.visible = true;
    state.title_text = "Display mode";
    const display_service::RefreshProfile current = display_service::GetRefreshProfile();
    for (size_t index = 0; index < std::size(kOptions); ++index) {
        const bool is_current = kOptions[index].profile == current;
        state.items.push_back({.label_text = kOptions[index].label, .checked = is_current});
        if (is_current) {
            state.selected_index = static_cast<int>(index);
        }
    }
    s_picker_active.store(true, std::memory_order_relaxed);
    const esp_err_t err = overlay_runtime::ShowSelectModal(state);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ClearPendingSelectModal();
    }
    return err;
}

bool HandleSelectModalSubmit(int selected_index)
{
    if (!s_picker_active.exchange(false, std::memory_order_relaxed)) {
        return false;
    }
    if (selected_index >= 0 && selected_index < static_cast<int>(std::size(kOptions))) {
        const esp_err_t err = display_service::SetRefreshProfile(kOptions[selected_index].profile);
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "Display mode applies until restart; saving failed: %s",
                     esp_err_to_name(err));
        }
    }
    return true;
}

void ClearPendingSelectModal()
{
    s_picker_active.store(false, std::memory_order_relaxed);
}

}  // namespace display_mode_runtime
