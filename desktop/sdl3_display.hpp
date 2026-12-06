#pragma once
#ifdef MVK_HAVE_SDL3
#include <SDL3/SDL.h>
#include <stdexcept>
#include <cstdint>
namespace mvk { namespace portable {
class SDL3Display {
    SDL_Window *window=nullptr;
    SDL_Renderer *renderer=nullptr;
    SDL_Texture *texture=nullptr;
    int w=0;
    bool initialized=false;
    void close(){if(texture)SDL_DestroyTexture(texture);if(renderer)SDL_DestroyRenderer(renderer);if(window)SDL_DestroyWindow(window);if(initialized)SDL_Quit();}
public:
    SDL3Display(int width,int height,int scale):w(width){
        if(!SDL_Init(SDL_INIT_VIDEO))throw std::runtime_error(SDL_GetError());initialized=true;
        try {
            window=SDL_CreateWindow("MicroVK Desktop",width*scale,height*scale,SDL_WINDOW_RESIZABLE);if(!window)throw std::runtime_error(SDL_GetError());
            renderer=SDL_CreateRenderer(window,nullptr);if(!renderer)throw std::runtime_error(SDL_GetError());
            texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGB565,SDL_TEXTUREACCESS_STREAMING,width,height);if(!texture)throw std::runtime_error(SDL_GetError());
            SDL_SetTextureScaleMode(texture,SDL_SCALEMODE_NEAREST);SDL_SetRenderVSync(renderer,0);
        }catch(...){close();throw;}
    }
    ~SDL3Display(){close();}
    SDL3Display(const SDL3Display&)=delete;
    SDL3Display& operator=(const SDL3Display&)=delete;
    bool quitRequested(){SDL_Event e;while(SDL_PollEvent(&e))if(e.type==SDL_EVENT_QUIT||(e.type==SDL_EVENT_KEY_DOWN&&e.key.key==SDLK_ESCAPE))return true;return false;}
    void present(const uint16_t *pixels){if(!SDL_UpdateTexture(texture,nullptr,pixels,w*2)||!SDL_RenderClear(renderer)||!SDL_RenderTexture(renderer,texture,nullptr,nullptr)||!SDL_RenderPresent(renderer))throw std::runtime_error(SDL_GetError());}
};
}}
#endif
