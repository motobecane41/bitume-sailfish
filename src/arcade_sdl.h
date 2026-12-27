#ifndef ARCADE_SDL_H
#define ARCADE_SDL_H
#include "arcade_ui.h"
#include <SDL.h>

/* Draw directly in renderer coordinates. Rotation is in quarter turns. */
static inline void arcade_color(SDL_Renderer *renderer,unsigned rgb,int alpha) {
    SDL_SetRenderDrawColor(renderer,(rgb>>16)&255,(rgb>>8)&255,rgb&255,alpha);
}
static inline void arcade_disc(SDL_Renderer *renderer,int x,int y,int r) {
    SDL_Rect rows[64];
    int n=0;
    for (int j=-r;j<=r;j++) {
        int dx=(int)sqrt((double)(r*r-j*j));
        SDL_Rect row={x-dx,y+j,2*dx+1,1};
        rows[n++]=row;
        if (n==64) { SDL_RenderFillRects(renderer,rows,n); n=0; }
    }
    if (n) SDL_RenderFillRects(renderer,rows,n);
}
static inline void arcade_draw_key(SDL_Renderer *renderer,int x,int y,int r,int icon,int held,int turn) {
    unsigned accent=arcade_accent(icon);
    int line=r/18+1, unit=(r+3)/6;
    if (unit<1) unit=1;
    arcade_color(renderer,accent,215);
    arcade_disc(renderer,x,y,r);
    arcade_color(renderer,held?accent:icon==ARC_CLOSE?0x992d47:0x151e36,255);
    arcade_disc(renderer,x,y,r-line);
    arcade_color(renderer,held?0x10142b:icon==ARC_CLOSE?0xffffff:accent,255);
    SDL_Rect cells[49];
    int n=0;
    const unsigned char *rows=arcade_icon(icon);
    for (int j=0;j<7;j++) for (int i=0;i<7;i++) {
        if (!(rows[j] & (64>>i))) continue;
        int u=i-3,v=j-3;
        SDL_Rect cell={x+(turn?-turn*v:u)*unit-unit/2,
                       y+(turn?turn*u:v)*unit-unit/2,unit,unit};
        cells[n++]=cell;
    }
    SDL_RenderFillRects(renderer,cells,n);
}
static inline void arcade_draw_close(SDL_Renderer *renderer,int w,int h,int turn) {
    ArcadeButton b=arcade_close(w,h);
    int x=turn>0?h-b.y:turn<0?b.y:b.x;
    int y=turn>0?b.x:turn<0?w-b.x:b.y;
    arcade_draw_key(renderer,x,y,b.r,ARC_CLOSE,0,turn);
}
static inline void arcade_draw_sides(SDL_Renderer *renderer,int w,int h,int y,int left,int right) {
    int side=w<h?w:h;
    int radius=arcade_scaled(side*9/100);
    int inset=radius+side/18;
    if (y>h-radius-side/40) y=h-radius-side/40;
    arcade_draw_key(renderer,inset,y,radius,ARC_LEFT,left,0);
    arcade_draw_key(renderer,w-inset,y,radius,ARC_RIGHT,right,0);
}
static inline void arcade_request_exit(void) {
    SDL_Event event;
    SDL_zero(event);
    event.type=SDL_QUIT;
    SDL_PushEvent(&event);
}
#endif
