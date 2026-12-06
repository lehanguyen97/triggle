#pragma once

#include <SDL3/SDL.h>

namespace app_events {

enum class WindowEventResult { Continue, Quit };

// Translates SDL window events into application intents. Events that may
// change the drawable pixel size (resize, expose, show/hide, minimize,
// restore, display change) set `resize_requested`; the app re-queries the
// pixel size on the next iteration instead of trusting event payloads.
// Quit/close requests report Quit. Null-event guards belong to the
// SDL_AppEvent callback, not here.
inline WindowEventResult translate_window_event(const SDL_Event& event, bool& resize_requested) {
  switch (event.type) {
  case SDL_EVENT_QUIT:
  case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
    return WindowEventResult::Quit;
  case SDL_EVENT_WINDOW_RESIZED:
  case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
  case SDL_EVENT_WINDOW_EXPOSED:
  case SDL_EVENT_WINDOW_RESTORED:
  case SDL_EVENT_WINDOW_SHOWN:
  case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
  case SDL_EVENT_WINDOW_MINIMIZED:
  case SDL_EVENT_WINDOW_HIDDEN:
    resize_requested = true;
    return WindowEventResult::Continue;
  default:
    return WindowEventResult::Continue;
  }
}

} // namespace app_events
