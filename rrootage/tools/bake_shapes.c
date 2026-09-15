/* bake_shapes.c — rRootage art baker.
 *
 * Methodology (user-mandated): the original game has NO sprite textures — every
 * visual is drawn procedurally with OpenGL immediate mode in screen.c. This
 * baker copies those draw functions VERBATIM (same math, same GL calls), renders
 * them offscreen through the same OpenGL (GDI Generic 1.1, deterministic), reads
 * the pixels back with glReadPixels and packs them into an ARGB8888 atlas.
 * Fidelity is constructive: additive-on-black readback == the exact contribution
 * the original adds to any background.
 *
 * Atlas pixel semantics for blit_dma_v2 op5 (ADD): per pixel,
 *   contribution = RGB (what the original adds), A = 255 if covered else 0.
 * Engine: out = RGB*(A*ga)/255 + dst  → identical to the original draw.
 *
 * Build (MinGW):  gcc bake_shapes.c -o bake.exe -lopengl32 -lglu32 -lgdi32 -luser32
 * Run:            bake.exe <out_dir>
 */
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *outDir;

/* ---------------- verbatim from degutil.c ---------------- */
#define DIV 1024
#define TAN_TABLE_SIZE 1024
#define SC_TABLE_SIZE 1024
static int tantbl[TAN_TABLE_SIZE+2];
int sctbl[SC_TABLE_SIZE+SC_TABLE_SIZE/4];
void initDegutil(void) {
  int i, d = 0;
  double od = 6.28/DIV;
  for ( i=0 ; i<TAN_TABLE_SIZE ; i++ ) {
    while ( (int)(sin(d*od)/cos(d*od)*TAN_TABLE_SIZE)<i ) d++;
    tantbl[i] = d;
  }
  tantbl[TAN_TABLE_SIZE] = tantbl[TAN_TABLE_SIZE+1] = 128;
  for ( i=0 ; i<SC_TABLE_SIZE+SC_TABLE_SIZE/4 ; i++ ) {
    sctbl[i] = (int)(sin(i*(6.28/SC_TABLE_SIZE))*256);
  }
}

/* ---------------- verbatim from screen.c (constants + draw funcs) ---------------- */
#define SHAPE_POINT_SIZE 0.05f
#define SHAPE_BASE_COLOR_R 250
#define SHAPE_BASE_COLOR_G 240
#define SHAPE_BASE_COLOR_B 180
#define CORE_HEIGHT 0.2f
#define CORE_RING_SIZE 0.6f
#define SHAPE_POINT_SIZE_L 0.07f
#define SHIP_DRUM_R 0.4f
#define SHIP_DRUM_WIDTH 0.05f
#define SHIP_DRUM_HEIGHT 0.35f
#define LASER_ALPHA 100
#define LASER_LINE_ALPHA 50
#define LASER_LINE_ROLL_SPEED 17
#define LASER_LINE_UP_SPEED 16
#define SHOT_WIDTH 0.1
#define SHOT_HEIGHT 0.2

static void drawSquare(GLfloat x1, GLfloat y1, GLfloat z1,
			GLfloat x2, GLfloat y2, GLfloat z2,
			GLfloat x3, GLfloat y3, GLfloat z3,
			GLfloat x4, GLfloat y4, GLfloat z4,
			int r, int g, int b) {
  glColor4ub(r, g, b, 64);
  glBegin(GL_TRIANGLE_FAN);
  glVertex3f(x1, y1, z1);
  glVertex3f(x2, y2, z2);
  glVertex3f(x3, y3, z3);
  glVertex3f(x4, y4, z4);
  glEnd();
}

static void drawRing(GLfloat x, GLfloat y, int d1, int d2, int r, int g, int b) {
  int i, d;
  float x1, y1, z1, x2, y2, z2, x3, y3, z3, x4, y4, z4;
  glPushMatrix();
  glTranslatef(x, y, 0);
  glRotatef((float)d1*360/1024, 0, 0, 1);
  glRotatef((float)d2*360/1024, 1, 0, 0);
  glColor4ub(r, g, b, 255);
  x1 = x2 = 0;
  y1 = y4 =  CORE_HEIGHT/2;
  y2 = y3 = -CORE_HEIGHT/2;
  z1 = z2 = CORE_RING_SIZE;
  for ( i=0,d=0 ; i<8 ; i++ ) {
    d+=(1024/8); d &= 1023;
    x3 = x4 = sctbl[d+256]*CORE_RING_SIZE/256;
    z3 = z4 = sctbl[d]    *CORE_RING_SIZE/256;
    drawSquare(x1, y1, z1, x2, y2, z2, x3, y3, z3, x4, y4, z4, r, g, b);
    x1 = x3; y1 = y3; z1 = z3;
    x2 = x4; y2 = y4; z2 = z4;
  }
  glPopMatrix();
}

void drawCore(GLfloat x, GLfloat y, int cnt, int r, int g, int b) {
  int i;
  float cy;
  glPushMatrix();
  glTranslatef(x, y, 0);
  glColor4ub(r, g, b, 255);
  glBegin(GL_TRIANGLE_FAN);
  glVertex3f(-SHAPE_POINT_SIZE_L, -SHAPE_POINT_SIZE_L,  0);
  glVertex3f( SHAPE_POINT_SIZE_L, -SHAPE_POINT_SIZE_L,  0);
  glVertex3f( SHAPE_POINT_SIZE_L,  SHAPE_POINT_SIZE_L,  0);
  glVertex3f(-SHAPE_POINT_SIZE_L,  SHAPE_POINT_SIZE_L,  0);
  glEnd();
  glPopMatrix();
  cy = y - CORE_HEIGHT*2.5f;
  for ( i=0 ; i<4 ; i++, cy+=CORE_HEIGHT ) {
    drawRing(x, cy, (cnt*(4+i))&1023, (sctbl[(cnt*(5+i))&1023]/4)&1023, r, g, b);
  }
}

void drawShipShape(GLfloat x, GLfloat y, float d, int inv) {
  int i;
  glPushMatrix();
  glTranslatef(x, y, 0);
  glColor4ub(255, 100, 100, 255);
  glBegin(GL_TRIANGLE_FAN);
  glVertex3f(-SHAPE_POINT_SIZE_L, -SHAPE_POINT_SIZE_L,  0);
  glVertex3f( SHAPE_POINT_SIZE_L, -SHAPE_POINT_SIZE_L,  0);
  glVertex3f( SHAPE_POINT_SIZE_L,  SHAPE_POINT_SIZE_L,  0);
  glVertex3f(-SHAPE_POINT_SIZE_L,  SHAPE_POINT_SIZE_L,  0);
  glEnd();
  if ( inv ) { glPopMatrix(); return; }
  glRotatef(d, 0, 1, 0);
  glColor4ub(120, 220, 100, 150);
  for ( i=0 ; i<8 ; i++ ) {
    glRotatef(45, 0, 1, 0);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-SHIP_DRUM_WIDTH, -SHIP_DRUM_HEIGHT, SHIP_DRUM_R);
    glVertex3f( SHIP_DRUM_WIDTH, -SHIP_DRUM_HEIGHT, SHIP_DRUM_R);
    glVertex3f( SHIP_DRUM_WIDTH,  SHIP_DRUM_HEIGHT, SHIP_DRUM_R);
    glVertex3f(-SHIP_DRUM_WIDTH,  SHIP_DRUM_HEIGHT, SHIP_DRUM_R);
    glEnd();
  }
  glPopMatrix();
}

void drawBomb(GLfloat x, GLfloat y, GLfloat width, int cnt) {
  int i, d, od, c;
  GLfloat x1, y1, x2, y2;
  d = cnt*48; d &= 1023;
  c = 4+(cnt>>3); if ( c > 16 ) c = 16;
  od = 1024/c;
  x1 = (sctbl[d]    *width)/256 + x;
  y1 = (sctbl[d+256]*width)/256 + y;
  for ( i=0 ; i<c ; i++ ) {
    d += od; d &= 1023;
    x2 = (sctbl[d]    *width)/256 + x;
    y2 = (sctbl[d+256]*width)/256 + y;
    glColor4ub(255, 255, 255, 255);
    glBegin(GL_LINES);
    glVertex3f(x1, y1, 0);
    glVertex3f(x2, y2, 0);
    glEnd();
    x1 = x2; y1 = y2;
  }
}

void drawCircle(GLfloat x, GLfloat y, GLfloat width, int cnt,
		int r1, int g1, int b1, int r2, int g2, int b2) {
  int i, d;
  GLfloat x1, y1, x2, y2;
  if ( (cnt&1) == 0 ) glColor4ub(r1, g1, b1, 64);
  else                glColor4ub(255, 255, 255, 64);
  glBegin(GL_TRIANGLE_FAN);
  glVertex3f(x, y, 0);
  d = cnt*48; d &= 1023;
  x1 = (sctbl[d]    *width)/256 + x;
  y1 = (sctbl[d+256]*width)/256 + y;
  glColor4ub(r2, g2, b2, 150);
  for ( i=0 ; i<16 ; i++ ) {
    d += 64; d &= 1023;
    x2 = (sctbl[d]    *width)/256 + x;
    y2 = (sctbl[d+256]*width)/256 + y;
    glVertex3f(x1, y1, 0);
    glVertex3f(x2, y2, 0);
    x1 = x2; y1 = y2;
  }
  glEnd();
}

void drawShape(GLfloat x, GLfloat y, GLfloat size, int d, int cnt, int type,
	       int r, int g, int b) {
  GLfloat sz, sz2;
  glPushMatrix();
  glTranslatef(x, y, 0);
  glColor4ub(r, g, b, 255);
  glBegin(GL_TRIANGLE_FAN);
  glVertex3f(-SHAPE_POINT_SIZE, -SHAPE_POINT_SIZE,  0);
  glVertex3f( SHAPE_POINT_SIZE, -SHAPE_POINT_SIZE,  0);
  glVertex3f( SHAPE_POINT_SIZE,  SHAPE_POINT_SIZE,  0);
  glVertex3f(-SHAPE_POINT_SIZE,  SHAPE_POINT_SIZE,  0);
  glEnd();
  switch ( type ) {
  case 0:
    sz = size/2;
    glRotatef((float)d*360/1024, 0, 0, 1);
    glDisable(GL_BLEND);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-sz, -sz,  0); glVertex3f( sz, -sz,  0); glVertex3f( 0, size,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(r, g, b, 150);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(-sz, -sz,  0); glVertex3f( sz, -sz,  0);
    glColor4ub(SHAPE_BASE_COLOR_R, SHAPE_BASE_COLOR_G, SHAPE_BASE_COLOR_B, 150);
    glVertex3f( 0, size,  0);
    glEnd();
    break;
  case 1:
    sz = size/2;
    glRotatef((float)((cnt*23)&1023)*360/1024, 0, 0, 1);
    glDisable(GL_BLEND);
    glBegin(GL_LINE_LOOP);
    glVertex3f(  0, -size,  0); glVertex3f( sz,     0,  0);
    glVertex3f(  0,  size,  0); glVertex3f(-sz,     0,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(r, g, b, 180);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(  0, -size,  0); glVertex3f( sz,     0,  0);
    glColor4ub(SHAPE_BASE_COLOR_R, SHAPE_BASE_COLOR_G, SHAPE_BASE_COLOR_B, 150);
    glVertex3f(  0,  size,  0); glVertex3f(-sz,     0,  0);
    glEnd();
    break;
  case 2:
    sz = size/4; sz2 = size/3*2;
    glRotatef((float)d*360/1024, 0, 0, 1);
    glDisable(GL_BLEND);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-sz, -sz2,  0); glVertex3f( sz, -sz2,  0);
    glVertex3f( sz,  sz2,  0); glVertex3f(-sz,  sz2,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(r, g, b, 120);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(-sz, -sz2,  0); glVertex3f( sz, -sz2,  0);
    glColor4ub(SHAPE_BASE_COLOR_R, SHAPE_BASE_COLOR_G, SHAPE_BASE_COLOR_B, 150);
    glVertex3f( sz, sz2,  0); glVertex3f(-sz, sz2,  0);
    glEnd();
    break;
  case 3:
    sz = size/2;
    glRotatef((float)((cnt*37)&1023)*360/1024, 0, 0, 1);
    glDisable(GL_BLEND);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-sz, -sz,  0); glVertex3f( sz, -sz,  0);
    glVertex3f( sz,  sz,  0); glVertex3f(-sz,  sz,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(r, g, b, 180);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(-sz, -sz,  0); glVertex3f( sz, -sz,  0);
    glColor4ub(SHAPE_BASE_COLOR_R, SHAPE_BASE_COLOR_G, SHAPE_BASE_COLOR_B, 150);
    glVertex3f( sz,  sz,  0); glVertex3f(-sz,  sz,  0);
    glEnd();
    break;
  case 4:
    sz = size/2;
    glRotatef((float)((cnt*53)&1023)*360/1024, 0, 0, 1);
    glDisable(GL_BLEND);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-sz/2, -sz,  0); glVertex3f( sz/2, -sz,  0);
    glVertex3f( sz,  -sz/2,  0); glVertex3f( sz,   sz/2,  0);
    glVertex3f( sz/2,  sz,  0); glVertex3f(-sz/2,  sz,  0);
    glVertex3f(-sz,   sz/2,  0); glVertex3f(-sz,  -sz/2,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(r, g, b, 220);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(-sz/2, -sz,  0); glVertex3f( sz/2, -sz,  0);
    glVertex3f( sz,  -sz/2,  0); glVertex3f( sz,   sz/2,  0);
    glColor4ub(SHAPE_BASE_COLOR_R, SHAPE_BASE_COLOR_G, SHAPE_BASE_COLOR_B, 150);
    glVertex3f( sz/2,  sz,  0); glVertex3f(-sz/2,  sz,  0);
    glVertex3f(-sz,   sz/2,  0); glVertex3f(-sz,  -sz/2,  0);
    glEnd();
    break;
  case 5:
    sz = size*2/3; sz2 = size/5;
    glRotatef((float)d*360/1024, 0, 0, 1);
    glDisable(GL_BLEND);
    glBegin(GL_LINE_STRIP);
    glVertex3f(-sz, -sz+sz2,  0); glVertex3f( 0, sz+sz2,  0); glVertex3f( sz, -sz+sz2,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(r, g, b, 150);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(-sz, -sz+sz2,  0); glVertex3f( sz, -sz+sz2,  0);
    glColor4ub(SHAPE_BASE_COLOR_R, SHAPE_BASE_COLOR_G, SHAPE_BASE_COLOR_B, 150);
    glVertex3f( 0, sz+sz2,  0);
    glEnd();
    break;
  case 6:
    sz = size/2;
    glRotatef((float)((cnt*13)&1023)*360/1024, 0, 0, 1);
    glDisable(GL_BLEND);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-sz, -sz,  0); glVertex3f(  0, -sz,  0); glVertex3f( sz,   0,  0);
    glVertex3f( sz,  sz,  0); glVertex3f(  0,  sz,  0); glVertex3f(-sz,   0,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(r, g, b, 210);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(-sz, -sz,  0); glVertex3f(  0, -sz,  0); glVertex3f( sz,   0,  0);
    glColor4ub(SHAPE_BASE_COLOR_R, SHAPE_BASE_COLOR_G, SHAPE_BASE_COLOR_B, 150);
    glVertex3f( sz,  sz,  0); glVertex3f(  0,  sz,  0); glVertex3f(-sz,   0,  0);
    glEnd();
    break;
  }
  glPopMatrix();
}

static int ikaClr[2][3][3] = {
  {{230, 230, 255}, {100, 100, 200}, {50, 50, 150}},
  {{0, 0, 0}, {200, 0, 0}, {100, 0, 0}},
};
void drawShapeIka(GLfloat x, GLfloat y, GLfloat size, int d, int cnt, int type, int c) {
  GLfloat sz, sz2, sz3;
  glPushMatrix();
  glTranslatef(x, y, 0);
  glColor4ub(ikaClr[c][0][0], ikaClr[c][0][1], ikaClr[c][0][2], 255);
  glDisable(GL_BLEND);
  glBegin(GL_TRIANGLE_FAN);
  glVertex3f(-SHAPE_POINT_SIZE, -SHAPE_POINT_SIZE,  0);
  glVertex3f( SHAPE_POINT_SIZE, -SHAPE_POINT_SIZE,  0);
  glVertex3f( SHAPE_POINT_SIZE,  SHAPE_POINT_SIZE,  0);
  glVertex3f(-SHAPE_POINT_SIZE,  SHAPE_POINT_SIZE,  0);
  glEnd();
  glColor4ub(ikaClr[c][0][0], ikaClr[c][0][1], ikaClr[c][0][2], 255);
  switch ( type ) {
  case 0:
    sz = size/2; sz2 = sz/3; sz3 = size*2/3;
    glRotatef((float)d*360/1024, 0, 0, 1);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-sz, -sz3,  0); glVertex3f( sz, -sz3,  0);
    glVertex3f( sz2, sz3,  0); glVertex3f(-sz2, sz3,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(ikaClr[c][1][0], ikaClr[c][1][1], ikaClr[c][1][2], 250);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(-sz, -sz3,  0); glVertex3f( sz, -sz3,  0);
    glColor4ub(ikaClr[c][2][0], ikaClr[c][2][1], ikaClr[c][2][2], 250);
    glVertex3f( sz2, sz3,  0); glVertex3f(-sz2, sz3,  0);
    glEnd();
    break;
  case 1:
    sz = size/2;
    glRotatef((float)((cnt*53)&1023)*360/1024, 0, 0, 1);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-sz/2, -sz,  0); glVertex3f( sz/2, -sz,  0);
    glVertex3f( sz,  -sz/2,  0); glVertex3f( sz,   sz/2,  0);
    glVertex3f( sz/2,  sz,  0); glVertex3f(-sz/2,  sz,  0);
    glVertex3f(-sz,   sz/2,  0); glVertex3f(-sz,  -sz/2,  0);
    glEnd();
    glEnable(GL_BLEND);
    glColor4ub(ikaClr[c][1][0], ikaClr[c][1][1], ikaClr[c][1][2], 250);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(-sz/2, -sz,  0); glVertex3f( sz/2, -sz,  0);
    glVertex3f( sz,  -sz/2,  0); glVertex3f( sz,   sz/2,  0);
    glColor4ub(ikaClr[c][2][0], ikaClr[c][2][1], ikaClr[c][2][2], 250);
    glVertex3f( sz/2,  sz,  0); glVertex3f(-sz/2,  sz,  0);
    glVertex3f(-sz,   sz/2,  0); glVertex3f(-sz,  -sz/2,  0);
    glEnd();
    break;
  }
  glPopMatrix();
}

static int shtClr[3][3][3] = {
  {{200, 200, 225}, {50, 50, 200}, {200, 200, 225}},
  {{100, 0, 0}, {100, 0, 0}, {200, 0, 0}},
  {{100, 200, 100}, {50, 100, 50}, {100, 200, 100}},
};
void drawShot(GLfloat x, GLfloat y, GLfloat d, int c, float width, float height) {
  glPushMatrix();
  glTranslatef(x, y, 0);
  glRotatef(d, 0, 0, 1);
  glColor4ub(shtClr[c][0][0], shtClr[c][0][1], shtClr[c][0][2], 240);
  glDisable(GL_BLEND);
  glBegin(GL_LINES);
  glVertex3f(-width, -height, 0); glVertex3f(-width,  height, 0);
  glVertex3f( width, -height, 0); glVertex3f( width,  height, 0);
  glEnd();
  glEnable(GL_BLEND);
  glColor4ub(shtClr[c][1][0], shtClr[c][1][1], shtClr[c][1][2], 240);
  glBegin(GL_TRIANGLE_FAN);
  glVertex3f(-width, -height, 0); glVertex3f( width, -height, 0);
  glColor4ub(shtClr[c][2][0], shtClr[c][2][1], shtClr[c][2][2], 240);
  glVertex3f( width,  height, 0); glVertex3f(-width,  height, 0);
  glEnd();
  glPopMatrix();
}

/* verbatim drawLaser from screen.c (uses sctbl) */
void drawLaser(GLfloat x, GLfloat y, GLfloat width, GLfloat height,
	       int cc1, int cc2, int cc3, int cc4, int cnt, int type) {
  int i, d;
  float gx, gy;
  glBegin(GL_TRIANGLE_FAN);
  if ( type != 0 ) { glColor4ub(cc1, cc1, cc1, LASER_ALPHA); glVertex3f(x-width, y, 0); }
  glColor4ub(cc2, 255, cc2, LASER_ALPHA);
  glVertex3f(x, y, 0);
  glColor4ub(cc4, 255, cc4, LASER_ALPHA);
  glVertex3f(x, y+height, 0);
  glColor4ub(cc3, cc3, cc3, LASER_ALPHA);
  glVertex3f(x-width, y+height, 0);
  glEnd();
  glBegin(GL_TRIANGLE_FAN);
  if ( type != 0 ) { glColor4ub(cc1, cc1, cc1, LASER_ALPHA); glVertex3f(x+width, y, 0); }
  glColor4ub(cc2, 255, cc2, LASER_ALPHA);
  glVertex3f(x, y, 0);
  glColor4ub(cc4, 255, cc4, LASER_ALPHA);
  glVertex3f(x, y+height, 0);
  glColor4ub(cc3, cc3, cc3, LASER_ALPHA);
  glVertex3f(x+width, y+height, 0);
  glEnd();
  if ( type == 2 ) return;
  glColor4ub(80, 240, 80, LASER_LINE_ALPHA);
  glBegin(GL_LINES);
  d = (cnt*LASER_LINE_ROLL_SPEED)&(512/4-1);
  for ( i=0 ; i<4 ; i++, d+=(512/4) ) {
    d &= 1023;
    gx = x + width*sctbl[d+256]/256.0f;
    if ( type == 1 ) glVertex3f(gx, y, 0);
    else             glVertex3f(x, y, 0);
    glVertex3f(gx, y+height, 0);
  }
  if ( type == 0 ) { glEnd(); return; }
  gy = y + (height/4/LASER_LINE_UP_SPEED) * (cnt&(LASER_LINE_UP_SPEED-1));
  for ( i=0 ; i<4 ; i++, gy+=height/4 ) {
    glVertex3f(x-width, gy, 0);
    glVertex3f(x+width, gy, 0);
  }
  glEnd();
}

/* verbatim bulletColor from foe.cc */
static int bulletColor[4][3] = {
  {180, 100, 50}, {100, 100, 140}, {150, 100, 120}, {100, 120, 150},
};

/* ---------------- baker infrastructure ---------------- */
/* world->screen pixel scale, derived from the original projection:
 * gluPerspective(45, 4/3), gluLookAt(0,0,zoom=15); field plane z=0.
 * visible height = 2*zoom*tan(22.5deg) GL units == 480 px. */
#define ZOOM 15.0f
static float PX(void) { return 480.0f/(2.0f*ZOOM*tanf(3.14159265f/8.0f)); }

#define MAXW 512
#define MAXH 512
static unsigned char cell[MAXW*MAXH*4];   /* RGBA readback */

typedef struct { char name[40]; int x, y, w, h; } Entry;
static Entry entries[256];
static int nentries;
static unsigned int atlas[2048*2048];
static int atlasW = 1024, atlasH = 0, packX = 0, packY = 0;

static void bakeBegin(int w, int h) { glViewport(0, 0, w, h); }
static void bakeOrtho(int w, int h) {
  float px = PX();
  glMatrixMode(GL_PROJECTION); glLoadIdentity();
  glOrtho(-(float)w/2/px, (float)w/2/px, -(float)h/2/px, (float)h/2/px, -10, 10);
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}
static void bakeClear(void) {
  glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT);
  glDisable(GL_TEXTURE_2D); glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE); glLineWidth(1);
}
/* render fn -> read back -> pack into atlas; A=255 where any channel>0 */
static void bakeCell(const char *name, int w, int h, void (*fn)(void)) {
  int i, px, py, ax, ay;
  bakeBegin(w, h); bakeOrtho(w, h); bakeClear();
  fn();
  glFinish();
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, cell);
  if (packX + w > atlasW) { packX = 0; packY = atlasH; }
  ax = packX; ay = packY;
  for (py = 0; py < h; py++) for (px = 0; px < w; px++) {
    int si = ((h-1-py)*w + px)*4;           /* GL bottom-up -> top-down */
    unsigned char r = cell[si], g = cell[si+1], b = cell[si+2];
    unsigned int a = (r|g|b) ? 255 : 0;
    atlas[(ay+py)*atlasW + ax+px] = ((unsigned int)a<<24)|(r<<16)|(g<<8)|b;
  }
  entries[nentries].x = ax; entries[nentries].y = ay;
  entries[nentries].w = w;  entries[nentries].h = h;
  strncpy(entries[nentries].name, name, 39);
  nentries++;
  packX += w;
  if (ay + h > atlasH) atlasH = ay + h;
}

static const char *outDir_fwd;
/* composite verification: original draw vs baked-cell composite on gray bg.
 * rotation via GL, same as the original does per frame. */
static double verifyCell(const char *name, int w, int h, void (*fn)(void),
                         int entryIdx, float rotDeg, float scale) {
  unsigned char *a, *b; int i, px; long maxd = 0, sum = 0;
  int W = w*2 + 40, H = h + 20;
  bakeBegin(W, H);
  glMatrixMode(GL_PROJECTION); glLoadIdentity();
  glOrtho(0, W, 0, H, -10, 10);
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
  /* verify over the game's real background domain: the field is near-black */
  glClearColor(8.0f/255, 10.0f/255, 12.0f/255, 0); glClear(GL_COLOR_BUFFER_BIT);
  glDisable(GL_TEXTURE_2D); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE); glLineWidth(1);
  /* left: original function, rotated */
  glPushMatrix();
  glTranslatef(20.0f + w/2, H/2.0f, 0);
  glRotatef(rotDeg, 0, 0, 1);
  glScalef(scale, scale, 1);
  fn();
  glPopMatrix();
  /* right: baked cell, textured, rotated the same way, additive */
  for (i = 0; i < w*h; i++) cell[i*4+3] = (cell[i*4]|cell[i*4+1]|cell[i*4+2]) ? 255 : 0;
  glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, 1);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, cell);
  glPushMatrix();
  glTranslatef(40.0f + w + w/2, H/2.0f, 0);
  glRotatef(rotDeg, 0, 0, 1);
  glScalef(scale, scale, 1);
  glColor4ub(255, 255, 255, 255);
  glBegin(GL_QUADS);
  glTexCoord2f(0, 1); glVertex3f(-(float)w/2, -(float)h/2, 0);
  glTexCoord2f(1, 1); glVertex3f( (float)w/2, -(float)h/2, 0);
  glTexCoord2f(1, 0); glVertex3f( (float)w/2,  (float)h/2, 0);
  glTexCoord2f(0, 0); glVertex3f(-(float)w/2,  (float)h/2, 0);
  glEnd();
  glPopMatrix();
  glDisable(GL_TEXTURE_2D);
  glFinish();
  a = malloc(W*H*3); b = malloc(W*H*3);
  glReadPixels(0, 0, W/2, H, GL_RGB, GL_UNSIGNED_BYTE, a);
  glReadPixels(W/2, 0, W/2, H, GL_RGB, GL_UNSIGNED_BYTE, b);
  for (i = 0; i < (W/2)*H*3; i++) {
    long d = abs((int)a[i] - (int)b[i]);
    if (d > maxd) maxd = d;
    sum += d;
  }
  printf("VERIFY %-26s rot=%5.1f scale=%.2f  maxdiff=%ld  sumdiff=%ld\n",
         name, rotDeg, scale, maxd, sum);
  /* save side-by-side bmp */
  {
    unsigned char *row = malloc(W*3);
    FILE *f; char path[300]; int y2;
    sprintf(path, "%s/verify_%s.bmp", outDir, name);
    for (i = 0; i < strlen(path); i++) if (path[i] == ' ') path[i] = '_';
    f = fopen(path, "wb");
    if (f) {
      int stride = (W*3 + 3) & ~3;
      unsigned int sz = 54 + stride*H;
      unsigned int zero = 0, off = 54, hdr = 40, plane = 1, bpp = 24;
      short one = 1;
      fwrite("BM", 1, 2, f); fwrite(&sz, 4, 1, f); fwrite(&zero, 4, 1, f);
      fwrite(&off, 4, 1, f); fwrite(&hdr, 4, 1, f); fwrite(&W, 4, 1, f);
      fwrite(&H, 4, 1, f); fwrite(&plane, 2, 1, f); fwrite(&bpp, 2, 1, f);
      fwrite(&zero, 4, 1, f); fwrite(&zero, 4, 1, f); fwrite(&zero, 4, 1, f);
      fwrite(&zero, 4, 1, f);
      for (y2 = H-1; y2 >= 0; y2--) {
        for (px = 0; px < W; px++) {
          row[px*3+2] = (y2*W+px < W*H) ? ((px < W/2) ? a[(y2*(W/2)+px)*3+2] : b[(y2*(W/2)+px-W/2)*3+2]) : 0;
          row[px*3+1] = (y2*W+px < W*H) ? ((px < W/2) ? a[(y2*(W/2)+px)*3+1] : b[(y2*(W/2)+px-W/2)*3+1]) : 0;
          row[px*3+0] = (y2*W+px < W*H) ? ((px < W/2) ? a[(y2*(W/2)+px)*3+0] : b[(y2*(W/2)+px-W/2)*3+0]) : 0;
        }
        fwrite(row, 1, stride, f);
      }
      fclose(f);
    }
    free(row);
  }
  free(a); free(b);
  return (double)maxd;
}

/* ---------------- WGL offscreen context ---------------- */
static HDC g_dc; static HGLRC g_rc; static HWND g_win;
static int glInit(void) {
  WNDCLASSA wc = {0};
  PIXELFORMATDESCRIPTOR pfd = {0};
  int pf;
  wc.style = CS_OWNDC; wc.lpfnWndProc = DefWindowProcA;
  wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "rrbake";
  RegisterClassA(&wc);
  g_win = CreateWindowExA(0, "rrbake", "", WS_POPUP, 0, 0, 512, 512, NULL, NULL, wc.hInstance, NULL);
  g_dc = GetDC(g_win);
  pfd.nSize = sizeof(pfd); pfd.nVersion = 1;
  pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_GENERIC_ACCELERATED;
  pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32;
  pfd.cDepthBits = 0; pfd.iLayerType = PFD_MAIN_PLANE;
  pf = ChoosePixelFormat(g_dc, &pfd);
  if (!pf || !SetPixelFormat(g_dc, pf, &pfd)) return 0;
  g_rc = wglCreateContext(g_dc);
  if (!g_rc || !wglMakeCurrent(g_dc, g_rc)) return 0;
  return 1;
}

/* ---------------- output helpers ---------------- */
static const char *outDir;
static void writeBMP(const char *name, unsigned int *pix, int w, int h) {
  char path[300]; FILE *f; int y, x;
  sprintf(path, "%s/%s", outDir, name);
  f = fopen(path, "wb");
  if (!f) { printf("cannot write %s\n", path); return; }
  {
    int stride = (w*3 + 3) & ~3;
    unsigned int sz = 54 + stride*h, zero = 0, off = 54, hdr = 40, plane = 1, bpp = 24;
    short one = 1;
    fwrite("BM", 1, 2, f); fwrite(&sz, 4, 1, f); fwrite(&zero, 4, 1, f);
    fwrite(&off, 4, 1, f); fwrite(&hdr, 4, 1, f); fwrite(&w, 4, 1, f);
    fwrite(&h, 4, 1, f); fwrite(&one, 2, 1, f); fwrite(&bpp, 2, 1, f);
    fwrite(&zero, 4, 1, f); fwrite(&zero, 4, 1, f); fwrite(&zero, 4, 1, f); fwrite(&zero, 4, 1, f);
    for (y = h-1; y >= 0; y--) {
      unsigned char *row = malloc(stride); memset(row, 0, stride);
      for (x = 0; x < w; x++) {
        unsigned int p = pix[y*w+x];
        row[x*3+0] = (p>>16)&255; row[x*3+1] = (p>>8)&255; row[x*3+2] = p&255;
      }
      fwrite(row, 1, stride, f); free(row);
    }
  }
  fclose(f);
}

/* ---------------- bake list ---------------- */
static void fn_bullet(int type, int color) {
  drawShape(0, 0, 1.0f, 0, 0, type, bulletColor[color][0], bulletColor[color][1], bulletColor[color][2]);
}
#define MKB(t,c) static void fn_b##t##c(void){ fn_bullet(t,c); }
MKB(0,0) MKB(0,1) MKB(0,2) MKB(0,3)
MKB(1,0) MKB(1,1) MKB(1,2) MKB(1,3)
MKB(2,0) MKB(2,1) MKB(2,2) MKB(2,3)
MKB(3,0) MKB(3,1) MKB(3,2) MKB(3,3)
MKB(4,0) MKB(4,1) MKB(4,2) MKB(4,3)
MKB(5,0) MKB(5,1) MKB(5,2) MKB(5,3)
MKB(6,0) MKB(6,1) MKB(6,2) MKB(6,3)
static void fn_ika00(void){ drawShapeIka(0,0,1.0f,0,0,0,0); }
static void fn_ika01(void){ drawShapeIka(0,0,1.0f,0,0,0,1); }
static void fn_ika10(void){ drawShapeIka(0,0,1.0f,0,0,1,0); }
static void fn_ika11(void){ drawShapeIka(0,0,1.0f,0,0,1,1); }
static void fn_shot0(void){ drawShot(0,0,0,0,SHOT_WIDTH,SHOT_HEIGHT); }
static void fn_shot1(void){ drawShot(0,0,0,1,SHOT_WIDTH,SHOT_HEIGHT); }
static void fn_shot2(void){ drawShot(0,0,0,2,SHOT_WIDTH,SHOT_HEIGHT); }
static void fn_ship0(void){ drawShipShape(0,0,0,0); }
static void fn_ship45(void){ drawShipShape(0,0,45,0); }
static void fn_ship90(void){ drawShipShape(0,0,90,0); }
static void fn_ship135(void){ drawShipShape(0,0,135,0); }
static void fn_core(void){ drawCore(0,0,0,255,60,60); }
static void fn_ring(void){ drawRing(0,0,0,0,255,60,60); }
static void fn_bomb0(void){ drawBomb(0,0,1.0f,0); }
static void fn_bomb2(void){ drawBomb(0,0,1.0f,2); }
static void fn_bomb4(void){ drawBomb(0,0,1.0f,4); }
static void fn_bomb6(void){ drawBomb(0,0,1.0f,6); }
static void fn_laser0(void){ drawLaser(0,-196,12,384,255,255,255,255,0,0); }
static void fn_laser1(void){ drawLaser(0,-196,12,384,64,255,128,192,0,1); }
static void fn_laser2(void){ drawLaser(0,-196,12,384,200,255,200,230,0,2); }

int main(int argc, char **argv) {
  int i;
  double worst = 0;
  if (argc < 2) { printf("usage: bake <outdir>\n"); return 1; }
  outDir = argv[1];
  CreateDirectoryA(outDir, NULL);
  if (!glInit()) { printf("GL init failed\n"); return 1; }
  initDegutil();
  printf("PX = %.3f px/world-unit\n", PX());

  /* bullets: 7 shapes x 4 colors, size=1 baked; HW affine supplies rotation+scale */
  bakeCell("bullet_t0_c0", 64,64, fn_b00); bakeCell("bullet_t0_c1", 64,64, fn_b01);
  bakeCell("bullet_t0_c2", 64,64, fn_b02); bakeCell("bullet_t0_c3", 64,64, fn_b03);
  bakeCell("bullet_t1_c0", 64,64, fn_b10); bakeCell("bullet_t1_c1", 64,64, fn_b11);
  bakeCell("bullet_t1_c2", 64,64, fn_b12); bakeCell("bullet_t1_c3", 64,64, fn_b13);
  bakeCell("bullet_t2_c0", 64,64, fn_b20); bakeCell("bullet_t2_c1", 64,64, fn_b21);
  bakeCell("bullet_t2_c2", 64,64, fn_b22); bakeCell("bullet_t2_c3", 64,64, fn_b23);
  bakeCell("bullet_t3_c0", 64,64, fn_b30); bakeCell("bullet_t3_c1", 64,64, fn_b31);
  bakeCell("bullet_t3_c2", 64,64, fn_b32); bakeCell("bullet_t3_c3", 64,64, fn_b33);
  bakeCell("bullet_t4_c0", 64,64, fn_b40); bakeCell("bullet_t4_c1", 64,64, fn_b41);
  bakeCell("bullet_t4_c2", 64,64, fn_b42); bakeCell("bullet_t4_c3", 64,64, fn_b43);
  bakeCell("bullet_t5_c0", 64,64, fn_b50); bakeCell("bullet_t5_c1", 64,64, fn_b51);
  bakeCell("bullet_t5_c2", 64,64, fn_b52); bakeCell("bullet_t5_c3", 64,64, fn_b53);
  bakeCell("bullet_t6_c0", 64,64, fn_b60); bakeCell("bullet_t6_c1", 64,64, fn_b61);
  bakeCell("bullet_t6_c2", 64,64, fn_b62); bakeCell("bullet_t6_c3", 64,64, fn_b63);
  bakeCell("ika_t0_c0", 64,64, fn_ika00); bakeCell("ika_t0_c1", 64,64, fn_ika01);
  bakeCell("ika_t1_c0", 64,64, fn_ika10); bakeCell("ika_t1_c1", 64,64, fn_ika11);
  bakeCell("shot_c0", 16,32, fn_shot0); bakeCell("shot_c1", 16,32, fn_shot1);
  bakeCell("shot_c2", 16,32, fn_shot2);
  bakeCell("ship_d0", 48,48, fn_ship0); bakeCell("ship_d45", 48,48, fn_ship45);
  bakeCell("ship_d90", 48,48, fn_ship90); bakeCell("ship_d135", 48,48, fn_ship135);
  bakeCell("core", 48,80, fn_core);
  bakeCell("ring", 48,48, fn_ring);
  bakeCell("bomb_f0", 96,96, fn_bomb0); bakeCell("bomb_f2", 96,96, fn_bomb2);
  bakeCell("bomb_f4", 96,96, fn_bomb4); bakeCell("bomb_f6", 96,96, fn_bomb6);
  bakeCell("laser_t0", 32,400, fn_laser0);
  bakeCell("laser_t1", 32,400, fn_laser1);
  bakeCell("laser_t2", 32,400, fn_laser2);

  /* ---- constructive verification: original vs baked+composite ---- */
  /* re-render each cell into `cell` right before verify (verifyCell textures `cell`) */
  #define VERIFY1(nm, w2, h2, f, rot, sc) do { \
    bakeBegin(w2,h2); bakeOrtho(w2,h2); bakeClear(); f(); glFinish(); \
    glReadPixels(0,0,w2,h2,GL_RGBA,GL_UNSIGNED_BYTE,cell); \
    { double d = verifyCell(nm,w2,h2,f,0,rot,sc); worst = worst > d ? worst : d; } \
  } while(0)
  VERIFY1("bullet_t3_c0_rot30", 64,64, fn_b30, 30.0f, 1.0f);
  VERIFY1("bullet_t0_c2_rot120", 64,64, fn_b02, 120.0f, 0.9f);
  VERIFY1("bullet_t4_c1_rot200", 64,64, fn_b41, 200.0f, 1.1f);
  VERIFY1("ika_t0_c0_rot75", 64,64, fn_ika00, 75.0f, 1.0f);
  VERIFY1("shot_c0_rot60", 16,32, fn_shot0, 60.0f, 1.0f);

  /* ---- outputs ---- */
  {
    char path[300]; FILE *f;
    unsigned int magic = 0x31524152; /* RRA1 */
    sprintf(path, "%s/atlas.bin", outDir);
    f = fopen(path, "wb");
    fwrite(&magic, 4, 1, f); fwrite(&atlasW, 4, 1, f); fwrite(&atlasH, 4, 1, f);
    fwrite(&nentries, 4, 1, f);
    fwrite(entries, sizeof(Entry), nentries, f);
    fwrite(atlas, 4, atlasW*atlasH, f);
    fclose(f);
    sprintf(path, "%s/atlas_manifest.txt", outDir);
    f = fopen(path, "w");
    fprintf(f, "atlas %dx%d, %d cells; contribution semantics: RGB=original additive contribution on black, A=coverage\n", atlasW, atlasH, nentries);
    for (i = 0; i < nentries; i++)
      fprintf(f, "%3d %-26s %4d %4d %3dx%3d\n", i, entries[i].name, entries[i].x, entries[i].y, entries[i].w, entries[i].h);
    fclose(f);
    writeBMP("atlas_preview.bmp", atlas, atlasW, atlasH);
  }
  printf("DONE: %d cells, atlas %dx%d, worst verify maxdiff=%.0f\n", nentries, atlasW, atlasH, worst);
  return 0;
}
