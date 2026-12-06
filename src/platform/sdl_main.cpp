#define SDL_MAIN_USE_CALLBACKS 1

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "platform/sdl_app.h"

SDL_AppResult SDLCALL SDL_AppInit(void** appstate, int argc, char* argv[]) {
  auto* app = sdl_app::create_app();
  if (!app) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Failed to allocate SdlApp");
    return SDL_APP_FAILURE;
  }
  *appstate = app;
  return app->initialize(argc, argv) ? SDL_APP_CONTINUE : SDL_APP_FAILURE;
}

SDL_AppResult SDLCALL SDL_AppIterate(void* appstate) {
  auto* app = static_cast<SdlApp*>(appstate);
  if (!app) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_AppIterate received null appstate");
    return SDL_APP_FAILURE;
  }
  return app->iterate();
}

SDL_AppResult SDLCALL SDL_AppEvent(void* appstate, SDL_Event* event) {
  auto* app = static_cast<SdlApp*>(appstate);
  if (!app) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_AppEvent received null appstate");
    return SDL_APP_FAILURE;
  }
  return app->handle_event(event);
}

void SDLCALL SDL_AppQuit(void* appstate, SDL_AppResult result) {
  (void)result;
  auto* app = static_cast<SdlApp*>(appstate);
  if (app) {
    app->shutdown();
    delete app;
  }
}
