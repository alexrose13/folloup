#ifndef DISPLAY_MODE_RUNTIME_H_
#define DISPLAY_MODE_RUNTIME_H_

#include "esp_err.h"

// The Settings hub's "Display" picker: Fast / Balanced / Crisp.
namespace display_mode_runtime {

esp_err_t ShowPicker();
// Returns true if the picker was the open select modal, so app_shell's submit chain stops here.
bool HandleSelectModalSubmit(int selected_index);
// Forget an open picker that was closed or replaced without a choice.
void ClearPendingSelectModal();

}  // namespace display_mode_runtime

#endif  // DISPLAY_MODE_RUNTIME_H_
