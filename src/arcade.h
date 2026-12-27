#ifndef ARCADE_H
#define ARCADE_H
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { AR_CAPACITY = 10 };
typedef struct {
    int64_t id;
    int role, x, y, cx, cy;
    uint32_t t0;
} ArcadeFinger;

typedef struct {
    int count;
    ArcadeFinger items[AR_CAPACITY];
} ArcadeTouches;

static inline ArcadeFinger *arcade_find(ArcadeTouches *pad, int64_t id)
{
    for (int i=0; i<pad->count; ++i)
        if (pad->items[i].id == id) return &pad->items[i];
    return NULL;
}

static inline ArcadeFinger *arcade_down(ArcadeTouches *pad, int64_t id, int x, int y, uint32_t now)
{
    if (pad->count == AR_CAPACITY || arcade_find(pad,id)) return NULL;
    ArcadeFinger initial = {id,-1,x,y,x,y,now};
    pad->items[pad->count] = initial;
    return &pad->items[pad->count++];
}

static inline ArcadeFinger *arcade_move(ArcadeTouches *pad, int64_t id, int x, int y)
{
    ArcadeFinger *f = arcade_find(pad,id);
    if (f) { f->x=x; f->y=y; }
    return f;
}

/* Return the released action. Any pointer into items may change on removal. */
static inline int arcade_up(ArcadeTouches *pad, int64_t id)
{
    ArcadeFinger *f = arcade_find(pad,id);
    if (!f) return -1;
    int role=f->role;
    *f=pad->items[--pad->count];
    return role;
}

static inline void arcade_cancel(ArcadeTouches *pad)
{
    pad->count=0;
}

enum { AR_LEFT=1, AR_RIGHT=2, AR_UP=4, AR_DOWN=8, AR_FIRE=16, AR_PAUSE=32 };
typedef struct { int x,y,r,action; } ArcadeButton;

/* QSettings stores root keys in [General]. Cache only the two controls,
   since some ports query them for every touch event. */
static inline const char *arcade_profile(const char *name)
{
    static int loaded;
    static char dead[16], target[16];
    int stick = strcmp(name,"ARCADE_DEAD")==0;
    if (!stick && strcmp(name,"ARCADE_TARGET")!=0) return NULL;
    if (!loaded) {
        loaded=1;
        const char *base=getenv("XDG_CONFIG_HOME");
        int xdg=base && *base=='/';
        if (!xdg) base=getenv("HOME");
        if (!base || *base!='/') return NULL;
        char path[4096];
        int n=snprintf(path,sizeof path,"%s%s/Harbour/Arcade.conf",base,xdg ? "" : "/.config");
        if (n<0 || (size_t)n>=sizeof path) return NULL;
        FILE *file=fopen(path,"r");
        if (!file) return NULL;
        char line[128];
        int general=0;
        while (fgets(line,sizeof line,file)) {
            if (!strchr(line,'\n') && !feof(file)) {
                int c;
                while ((c=fgetc(file))!=EOF && c!='\n') {}
                continue;
            }
            line[strcspn(line,"\r\n")]=0;
            if (line[0]=='[') general=strcmp(line,"[General]")==0;
            if (!general) continue;
            if (!strncmp(line,"dead=",5) && strlen(line+5)<sizeof dead)
                strcpy(dead,line+5);
            if (!strncmp(line,"target=",7) && strlen(line+7)<sizeof target)
                strcpy(target,line+7);
        }
        fclose(file);
    }
    return stick ? dead : target;
}

static inline int arcade_option(const char *name,int fallback,int low,int high)
{
    const char *s = getenv(name);
    char *end;
    if (!s || !*s) s=arcade_profile(name);
    if (!s || !*s) return fallback;
    long n = strtol(s,&end,10);
    return *end || n<low || n>high ? fallback : (int)n;
}

static inline int arcade_stick(int dx,int dy,int radius,int deadPercent)
{
    int dead=radius*deadPercent/100;
    int x=abs(dx), y=abs(dy), bits=0;
    if (x>dead && x*5>y*2) bits |= dx<0 ? AR_LEFT : AR_RIGHT;
    if (y>dead && y*5>x*2) bits |= dy<0 ? AR_UP : AR_DOWN;
    return bits;
}

/* Return the closest button index, preserving layout order for ties. */
static inline int arcade_hit(const ArcadeButton *buttons,int count,int x,int y,int scale)
{
    int best=-1;
    long long nearest=0;
    for (int i=0;i<count;i++) {
        long long dx=x-buttons[i].x, dy=y-buttons[i].y;
        long long radius=buttons[i].r*scale/100;
        long long distance=dx*dx+dy*dy;
        if (distance<=radius*radius && (best<0 || distance<nearest)) {
            nearest=distance;
            best=i;
        }
    }
    return best;
}
#endif
