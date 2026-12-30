#include "epaper_ui/splash_screen.h"

#include "render_utils.h"

namespace epaper_ui {
namespace {

constexpr const char* kProductName = "Folloup";
constexpr auto kNameRole = design::TypographyRole::kDisplay;

}  // namespace

void DrawSplashScreen(uint8_t* framebuffer,
                      int raw_width,
                      int raw_height,
                      int portrait_width,
                      int portrait_height)
{
    if (framebuffer == nullptr) {
        return;
    }
    FillPortraitRect(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                     {0, 0, portrait_width, portrait_height}, design::color::kWhite);
    DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                       CenterOffset(portrait_width, MeasureText(kNameRole, kProductName)),
                       CenterOffset(portrait_height, LineHeight(kNameRole)), kProductName,
                       kNameRole, design::color::kTextPrimary);
}

}  // namespace epaper_ui
