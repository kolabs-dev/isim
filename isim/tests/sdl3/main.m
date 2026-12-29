#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>

static SDL_Window *window;
static SDL_Renderer *renderer;

static bool draw(Uint8 r, Uint8 g, Uint8 b)
{
    return SDL_SetRenderDrawColor(renderer, r, g, b, 255) && SDL_RenderClear(renderer) && SDL_RenderPresent(renderer);
}

SDL_AppResult SDL_AppInit(void **state, int argc, char **argv)
{
    if (!SDL_Init(SDL_INIT_VIDEO) || !(window = SDL_CreateWindow("SDL3", 320, 480, SDL_WINDOW_HIGH_PIXEL_DENSITY))) {
        fprintf(stderr, "SDL initialization failed: %s\n", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    renderer = SDL_CreateRenderer(window, NULL);
    int w, h;
    if (!renderer || !SDL_GetWindowSize(window, &w, &h) || !draw(0, 0, 255)) {
        fprintf(stderr, "SDL rendering failed: %s\n", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    fprintf(stderr, "SDL %d %s %dx%d %s\n", SDL_GetVersion(), SDL_GetCurrentVideoDriver(), w, h, SDL_GetRendererName(renderer));
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void *state, SDL_Event *event)
{
    if (event->type == SDL_EVENT_FINGER_DOWN || event->type == SDL_EVENT_FINGER_UP) {
        fprintf(stderr, "finger %s %.6f %.6f\n", event->type == SDL_EVENT_FINGER_DOWN ? "down" : "up",
                event->tfinger.x, event->tfinger.y);
        if (!draw(255, 128, 0)) {
            return SDL_APP_FAILURE;
        }
    }
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *state) { return SDL_APP_CONTINUE; }
void SDL_AppQuit(void *state, SDL_AppResult result)
{
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
}
