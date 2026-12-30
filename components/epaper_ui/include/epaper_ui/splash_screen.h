#ifndef EPAPER_UI_SPLASH_SCREEN_H_
#define EPAPER_UI_SPLASH_SCREEN_H_

#include <cstdint>

namespace epaper_ui {

// Startup screen: the product name, centered on a white page.
void DrawSplashScreen(uint8_t* framebuffer,
                      int raw_width,
                      int raw_height,
                      int portrait_width,
                      int portrait_height);

}  // namespace epaper_ui

#endif  // EPAPER_UI_SPLASH_SCREEN_H_
