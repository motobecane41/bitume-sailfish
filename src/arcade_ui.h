#ifndef ARCADE_UI_H
#define ARCADE_UI_H
#include "arcade.h"
#include <math.h>

/* All dimensions refer to the unrotated playfield. ARCADE_TARGET adds
   touch tolerance independently of the visible control size. */
static inline int arcade_size(void) {
    static int value;
    if (!value) value=arcade_option("ARCADE_SIZE",100,80,150);
    return value;
}
static inline int arcade_scaled(int pixels) {
    return (pixels*arcade_size()+50)/100;
}
enum ArcadeIcon {
    ARC_LEFT, ARC_RIGHT, ARC_UP, ARC_DOWN, ARC_FIRE, ARC_PAUSE,
    ARC_CLOSE, ARC_ROTATE, ARC_BACK, ARC_OK, ARC_MOVE
};
static inline unsigned arcade_accent(int icon) {
    if (icon==ARC_CLOSE) return 0xff6389;
    if (icon==ARC_FIRE || icon==ARC_ROTATE || icon==ARC_OK) return 0xff92ae;
    return icon==ARC_RIGHT || icon==ARC_PAUSE ? 0x81d5ff : 0x75edcb;
}
static inline ArcadeButton arcade_close(int w,int h) {
    int side=w<h?w:h;
    int r=arcade_scaled(side*48/1000);
    if (r<1) r=1;
    int inset=side*3/100+r;
    ArcadeButton result={inset,inset,r,ARC_CLOSE};
    return result;
}
static inline int arcade_close_hit(int w,int h,int x,int y) {
    ArcadeButton b=arcade_close(w,h);
    return arcade_hit(&b,1,x,y,115)>=0;
}

/* Seven-bit rows, shared between SDL, OpenGL and the SuperTux canvas. */
static inline const unsigned char *arcade_icon(int icon) {
    static const unsigned char rows[][7]={
        {8,16,32,127,32,16,8}, {8,4,2,127,2,4,8},
        {8,28,42,73,8,8,8}, {8,8,8,73,42,28,8},
        {8,20,34,73,34,20,8}, {54,54,54,54,54,54,54},
        {65,34,20,8,20,34,65}, {29,35,71,64,65,34,28},
        {16,32,126,65,17,1,62}, {0,1,2,68,40,16,0},
        {8,28,8,127,8,28,8}
    };
    return rows[icon];
}
#endif
