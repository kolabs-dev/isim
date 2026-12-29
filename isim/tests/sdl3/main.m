#define SDL_MAIN_USE_CALLBACKS 1
#import <UIKit/UIKit.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>

static SDL_Window *window;
static UIView *view;

SDL_AppResult SDL_AppInit(void **state, int argc, char **argv)
{
    if (!SDL_Init(SDL_INIT_VIDEO) || !(window = SDL_CreateWindow("SDL3", 320, 480, SDL_WINDOW_HIGH_PIXEL_DENSITY))) {
        fprintf(stderr, "SDL initialization failed: %s\n", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    UIWindow *ui = (__bridge UIWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
    view = ui.rootViewController.view;
    int w, h;
    if (!view || !SDL_GetWindowSize(window, &w, &h)) {
        return SDL_APP_FAILURE;
    }
    view.backgroundColor = UIColor.blueColor;
    fprintf(stderr, "SDL %d %s %dx%d\n", SDL_GetVersion(), SDL_GetCurrentVideoDriver(), w, h);
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void *state, SDL_Event *event)
{
    if (event->type == SDL_EVENT_FINGER_DOWN || event->type == SDL_EVENT_FINGER_UP) {
        fprintf(stderr, "finger %s %.6f %.6f\n", event->type == SDL_EVENT_FINGER_DOWN ? "down" : "up",
                event->tfinger.x, event->tfinger.y);
        view.backgroundColor = UIColor.orangeColor;
    }
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *state) { return SDL_APP_CONTINUE; }
void SDL_AppQuit(void *state, SDL_AppResult result) { SDL_DestroyWindow(window); }
