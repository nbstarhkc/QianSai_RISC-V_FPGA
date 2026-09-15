/* bake_shapes2.c — rRootage art baker, native-pixel-scale edition.
 *
 * Difference from v1 (bake_shapes.c): every cell is rendered through the GAME's
 * own projection (gluPerspective(45), camera at z=15 -> 38.627 px/world-unit)
 * and cropped to its bounding box, so the atlas pixel size of an element equals
 * exactly what the original shows on screen. No resampling, no scale guessing:
 * in-game blit scale = actualSize / nominal (1.0 == 1:1 native pixels).
 * The anchor (ax, ay) records where the world origin sits inside the cell.
 *
 * Draw functions come from shapes_verbatim.h (character-for-character copies).
 * Build: gcc bake_shapes2.c -o bake2.exe -lopengl32 -lglu32 -lgdi32 -luser32
 * Run:   bake2.exe <out_dir> <rrootage_images_dir>
 */
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shapes_verbatim.h"

const char *outDir;

#define MAXW 640
#define MAXH 480
#define ATLAS_MAX 2048

typedef struct { char name[40]; int x, y, w, h, ax, ay; float nominal; } Entry;
static Entry entries[256];
static int nentries;
static unsigned int atlas[ATLAS_MAX*ATLAS_MAX];
static int atlasW = 1024, atlasH, packX, packY;

static const float PXF = 480.0f/(2.0f*15.0f*tanf(3.14159265f/8.0f)); /* 38.627 */

static HDC g_dc; static HGLRC g_rc; static HWND g_win;
static int glInit(void) {
  WNDCLASSA wc = {0};
  PIXELFORMATDESCRIPTOR pfd = {0};
  int pf;
  wc.style = CS_OWNDC; wc.lpfnWndProc = DefWindowProcA;
  wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "rrbake2";
  RegisterClassA(&wc);
  g_win = CreateWindowExA(0, "rrbake2", "", WS_POPUP, 0, 0, 512, 512, NULL, NULL, wc.hInstance, NULL);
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

static void bakeClear(void) {
  glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT);
  glDisable(GL_TEXTURE_2D); glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE); glLineWidth(1);
}

/* Pack a bottom-up RGBA readback into the atlas, cropped to (minx..maxx, miny..maxy).
 * Pixels: A = coverage (255 where any channel lit), RGB = additive contribution. */
static void packCrop(const char *name, const unsigned char *rgba, int bufw, int bufh,
                     int minx, int miny, int maxx, int maxy, float nominal) {
  int w, h, px, py, ax0, ay0, i;
  if (maxx < 0) { printf("WARN %s: empty bake\n", name); minx = bufw/2; maxx = minx+3; miny = bufh/2; maxy = miny+3; }
  if (minx > 0) minx--; if (miny > 0) miny--;
  if (maxx < bufw-1) maxx++; if (maxy < bufh-1) maxy++;
  w = maxx - minx + 1; h = maxy - miny + 1;
  if (packX + w > atlasW) { packX = 0; packY = atlasH; }
  ax0 = packX; ay0 = packY;
  for (py = 0; py < h; py++) for (px = 0; px < w; px++) {
    int gx = minx + px, gy = miny + py;          /* gy is bottom-up */
    int si = (gy*bufw + gx)*4;
    unsigned char r = rgba[si], g = rgba[si+1], b = rgba[si+2];
    unsigned int a = (r|g|b) ? 255u : 0u;
    atlas[(ay0 + (h-1-py))*atlasW + ax0+px] =
      (a<<24)|((unsigned int)r<<16)|((unsigned int)g<<8)|b;
  }
  { /* diagnostic: what actually landed in the atlas for this cell */
    unsigned int sum = 0, mx = 0; int q;
    for (q = 0; q < w*h; q++) {
      unsigned int v = atlas[(ay0 + q/w)*atlasW + ax0 + q%w];
      unsigned int lum = ((v>>16)&255) | ((v>>8)&255) | (v&255);
      sum += lum; if (lum > mx) mx = lum;
    }
    printf("PACK %-18s %3dx%-3d src %d %d %d %d max %u sum %u",
           name, w, h, minx, maxx, miny, maxy, mx, sum);
    puts("");
  }
  i = nentries;
  entries[i].x = ax0; entries[i].y = ay0; entries[i].w = w; entries[i].h = h;
  entries[i].ax = bufw/2 - minx;                 /* world origin column in the crop */
  entries[i].ay = (h-1) - (bufh/2 - miny);       /* world origin row, top-down */
  entries[i].nominal = nominal;
  strncpy(entries[i].name, name, 39); entries[i].name[39] = 0;
  nentries++;
  packX += w;
  if (ay0 + h > atlasH) atlasH = ay0 + h;
}

static unsigned char big_rgba[MAXW*MAXH*4];

static void bakeCellP(const char *name, void (*fn)(void), float nominal) {
  int px, py, minx = MAXW, miny = MAXH, maxx = -1, maxy = -1;
  glViewport(0, 0, MAXW, MAXH);
  glMatrixMode(GL_PROJECTION); glLoadIdentity();
  gluPerspective(45.0, (GLdouble)MAXW/(GLdouble)MAXH, 0.1, 720.0);
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
  gluLookAt(0,0,15, 0,0,0, 0,1,0);
  bakeClear();
  fn();
  glFinish();
  glReadPixels(0, 0, MAXW, MAXH, GL_RGBA, GL_UNSIGNED_BYTE, big_rgba);
  for (py = 0; py < MAXH; py++) for (px = 0; px < MAXW; px++) {
    int si = (py*MAXW + px)*4;
    if (big_rgba[si] || big_rgba[si+1] || big_rgba[si+2]) {
      if (px < minx) minx = px; if (px > maxx) maxx = px;
      if (py < miny) miny = py; if (py > maxy) maxy = py;
    }
  }
  packCrop(name, big_rgba, MAXW, MAXH, minx, miny, maxx, maxy, nominal);
}

/* ---- item wrappers ---- */
static int bulletColor_[4][3] = { {180,100,50},{100,100,140},{150,100,120},{100,120,150} };
#define BB(t,c) static void f_b##t##c(void){ drawShape(0,0,0.36f,0,0,t, bulletColor_[c][0],bulletColor_[c][1],bulletColor_[c][2]); }
BB(0,0) BB(0,1) BB(0,2) BB(0,3) BB(1,0) BB(1,1) BB(1,2) BB(1,3)
BB(2,0) BB(2,1) BB(2,2) BB(2,3) BB(3,0) BB(3,1) BB(3,2) BB(3,3)
BB(4,0) BB(4,1) BB(4,2) BB(4,3) BB(5,0) BB(5,1) BB(5,2) BB(5,3)
BB(6,0) BB(6,1) BB(6,2) BB(6,3)
static void f_ika00(void){ drawShapeIka(0,0,0.36f,0,0,0,0); }
static void f_ika01(void){ drawShapeIka(0,0,0.36f,0,0,0,1); }
static void f_ika10(void){ drawShapeIka(0,0,0.36f,0,0,1,0); }
static void f_ika11(void){ drawShapeIka(0,0,0.36f,0,0,1,1); }
static void f_shot0(void){ drawShot(0,0,0,0,SHOT_WIDTH,SHOT_HEIGHT); }
static void f_shot1(void){ drawShot(0,0,0,1,SHOT_WIDTH,SHOT_HEIGHT); }
static void f_shot2(void){ drawShot(0,0,0,2,SHOT_WIDTH,SHOT_HEIGHT); }
static void f_ship0(void){ drawShipShape(0,0,0,0); }
static void f_ship1(void){ drawShipShape(0,0,11.25f,0); }
static void f_ship2(void){ drawShipShape(0,0,22.5f,0); }
static void f_ship3(void){ drawShipShape(0,0,33.75f,0); }
static void f_shipi(void){ drawShipShape(0,0,0,1); }
static void f_ring0(void){ drawRing(0,0,0,0,240,240,120); }
static void f_ring1(void){ drawRing(0,0,0,256,240,240,120); }
static void f_ring2(void){ drawRing(0,0,0,512,240,240,120); }
static void f_ring3(void){ drawRing(0,0,0,768,240,240,120); }
static void f_ring0d(void){ drawRing(0,0,0,0,120,255,60); }
static void f_ring1d(void){ drawRing(0,0,0,256,120,255,60); }
static void f_ring2d(void){ drawRing(0,0,0,512,120,255,60); }
static void f_ring3d(void){ drawRing(0,0,0,768,120,255,60); }
static void coreSquare(int r, int g, int b) {
  glPushMatrix();
  glColor4ub(r, g, b, 255);
  glBegin(GL_TRIANGLE_FAN);
  glVertex3f(-SHAPE_POINT_SIZE_L, -SHAPE_POINT_SIZE_L,  0);
  glVertex3f( SHAPE_POINT_SIZE_L, -SHAPE_POINT_SIZE_L,  0);
  glVertex3f( SHAPE_POINT_SIZE_L,  SHAPE_POINT_SIZE_L,  0);
  glVertex3f(-SHAPE_POINT_SIZE_L,  SHAPE_POINT_SIZE_L,  0);
  glEnd();
  glPopMatrix();
}
static void f_core(void){ coreSquare(240,240,120); }
/* boss-body primitives: 1-world-unit line and the unit-square triangle half
 * used to fill drawBossWing's trapezoids exactly (2 triangles per wing). */
static void f_line(void){ drawLine(0,-0.5f,0, 0,0.5f,0, 240,240,120, 240); }
/* background grid lines (background.c plane colours) */
static void f_line_bg0(void){ drawLine(0,-0.5f,0, 0,0.5f,0, 250,200,20, 100); }
static void f_line_bg1(void){ drawLine(0,-0.5f,0, 0,0.5f,0, 200,150,20, 50); }
static void f_line_dmg(void){ drawLine(0,-0.5f,0, 0,0.5f,0, 120,255,60, 240); }
static void f_tri(void){ drawSquare(0,0,0, 1,0,0, 0,1,0, 0,1,0, 240,240,120); }
static void f_tri_dmg(void){ drawSquare(0,0,0, 1,0,0, 0,1,0, 0,1,0, 120,255,60); }

static void f_cored(void){ coreSquare(120,255,60); }
/* star / smoke: original texture path (GL_LINEAR + mipmaps) */
static GLuint starTex, smokeTex, titleTex;
static void loadBMP24(const char *path, GLuint *tex) {
  FILE *f = fopen(path, "rb"); unsigned char *d; int w, h, off, stride, y, x;
  unsigned char *rgb; long n;
  if (!f) { printf("cannot open %s\n", path); return; }
  fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
  d = malloc(n); fread(d, 1, n, f); fclose(f);
  off = *(int*)(d+10); w = *(int*)(d+18); h = *(int*)(d+22);
  stride = (w*3+3)&~3;
  rgb = malloc(w*h*3);
  for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
    unsigned char *s = d + off + (h-1-y)*stride + x*3;
    rgb[(y*w+x)*3+0] = s[2]; rgb[(y*w+x)*3+1] = s[1]; rgb[(y*w+x)*3+2] = s[0];
  }
  glGenTextures(1, tex);
  glBindTexture(GL_TEXTURE_2D, *tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
  gluBuild2DMipmaps(GL_TEXTURE_2D, 3, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb);
  free(rgb); free(d);
}
static void starQuad(int which, float size) {
  glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, which ? starTex : smokeTex);
  glColor4ub(255,255,255,255);
  glBegin(GL_TRIANGLE_FAN);
  glTexCoord2f(0.0f, 1.0f); glVertex3f(-size, -size,  0);
  glTexCoord2f(1.0f, 1.0f); glVertex3f( size, -size,  0);
  glTexCoord2f(1.0f, 0.0f); glVertex3f( size,  size,  0);
  glTexCoord2f(0.0f, 0.0f); glVertex3f(-size,  size,  0);
  glEnd();
  glDisable(GL_TEXTURE_2D);
}
static void f_star_big(void){ starQuad(1, 1.0f); }
static void f_star_small(void){ starQuad(1, 0.5f); }
static void f_smoke_big(void){ starQuad(0, 0.5f); }
static void f_smoke_small(void){ starQuad(0, 0.25f); }
/* laser: 0.41-unit segment, hue cycles by 12 per shot -> 8 baked hues.
 * LASER_SCREEN_HEIGHT / width are the original laser.c expressions:
 *   LASER_SPEED(4096)/FIELD_SCREEN_RATIO(10000.0f) = 0.4096
 *   LASER_WIDTH(4800)/FIELD_SCREEN_RATIO          = 0.48  */
#define LASER_SCREEN_HEIGHT (4096/10000.0f)
#define LASER_HALF_WIDTH    (4800/10000.0f)
static const int lhue[8] = {0,32,64,96,128,160,192,224};
#define LF(t,h) static void lf_##t##_##h(void){ int b=lhue[h]; drawLaser(0, -(float)LASER_SCREEN_HEIGHT/2, (float)LASER_HALF_WIDTH, (float)LASER_SCREEN_HEIGHT, b, (b+12)&255, (b+24)&255, (b+36)&255, 0, t); }
LF(0,0) LF(0,1) LF(0,2) LF(0,3) LF(0,4) LF(0,5) LF(0,6) LF(0,7)
LF(1,0) LF(1,1) LF(1,2) LF(1,3) LF(1,4) LF(1,5) LF(1,6) LF(1,7)
LF(2,0) LF(2,1) LF(2,2) LF(2,3) LF(2,4) LF(2,5) LF(2,6) LF(2,7)

static void (*laser_fn[3][8])(void) = {
  {lf_0_0,lf_0_1,lf_0_2,lf_0_3,lf_0_4,lf_0_5,lf_0_6,lf_0_7},
  {lf_1_0,lf_1_1,lf_1_2,lf_1_3,lf_1_4,lf_1_5,lf_1_6,lf_1_7},
  {lf_2_0,lf_2_1,lf_2_2,lf_2_3,lf_2_4,lf_2_5,lf_2_6,lf_2_7},
};

/* title: drawn in screen space; bake 1:1 into a 120x36 cell */
static void bakeTitle(void) {
  int px, py, minx = 120, miny = 36, maxx = -1, maxy = -1;
  static unsigned char tb[120*36*4];
  glViewport(0, 0, 120, 36);
  glMatrixMode(GL_PROJECTION); glLoadIdentity();
  glOrtho(0, 120, 36, 0, -1, 1);      /* y down, same handedness as the game */
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
  bakeClear();
  glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, titleTex);
  glColor4ub(255,255,255,255);
  glBegin(GL_TRIANGLE_FAN);
  glTexCoord2f(0.0f, 0.0f); glVertex3f(0,   0,  0);
  glTexCoord2f(1.0f, 0.0f); glVertex3f(120, 0,  0);
  glTexCoord2f(1.0f, 1.0f); glVertex3f(120, 36, 0);
  glTexCoord2f(0.0f, 1.0f); glVertex3f(0,   36, 0);
  glEnd();
  glDisable(GL_TEXTURE_2D);
  glFinish();
  glReadPixels(0, 0, 120, 36, GL_RGBA, GL_UNSIGNED_BYTE, tb);
  for (py = 0; py < 36; py++) for (px = 0; px < 120; px++) {
    int si = (py*120+px)*4;
    if (tb[si] || tb[si+1] || tb[si+2]) {
      if (px < minx) minx = px; if (px > maxx) maxx = px;
      if (py < miny) miny = py; if (py > maxy) maxy = py;
    }
  }
  packCrop("title", tb, 120, 36, minx, miny, maxx, maxy, 1.0f);
}

static void writeBMP(const char *name, unsigned int *pix, int w, int h) {
  char path[300]; FILE *f; int y, x;
  sprintf(path, "%s/%s", outDir, name);
  f = fopen(path, "wb");
  if (!f) { printf("cannot write %s\n", path); return; }
  { int stride = (w*3+3)&~3; unsigned int sz = 54 + stride*h, zero = 0, off = 54, hdr = 40, plane = 1, bpp = 24;
    short one = 1;
    fwrite("BM",1,2,f); fwrite(&sz,4,1,f); fwrite(&zero,4,1,f); fwrite(&off,4,1,f);
    fwrite(&hdr,4,1,f); fwrite(&w,4,1,f); fwrite(&h,4,1,f);
    fwrite(&one,2,1,f); fwrite(&bpp,2,1,f);
    fwrite(&zero,4,1,f); fwrite(&zero,4,1,f); fwrite(&zero,4,1,f);
    fwrite(&zero,4,1,f); fwrite(&zero,4,1,f); fwrite(&zero,4,1,f);
    for (y = h-1; y >= 0; y--) {
      unsigned char *row = malloc(stride); memset(row, 0, stride);
      for (x = 0; x < w; x++) { unsigned int p = pix[y*w+x];
        row[x*3+0]=(p>>16)&255; row[x*3+1]=(p>>8)&255; row[x*3+2]=p&255; }
      fwrite(row,1,stride,f); free(row);
    }
  }
  fclose(f);
}

int main(int argc, char **argv) {
  int i, t, h2; char path[300]; FILE *f;
  if (argc < 2) { printf("usage: bake2 <outdir> [images_dir]\n"); return 1; }
  outDir = argv[1];
  CreateDirectoryA(outDir, NULL);
  if (!glInit()) { printf("GL init failed\n"); return 1; }
  initDegutil();
  if (argc >= 3) {
    sprintf(path, "%s\\star.bmp", argv[2]); loadBMP24(path, &starTex);
    sprintf(path, "%s\\smoke.bmp", argv[2]); loadBMP24(path, &smokeTex);
    sprintf(path, "%s\\title.bmp", argv[2]); loadBMP24(path, &titleTex);
  } else printf("WARN: no images dir - star/smoke/title skipped\n");
  printf("PX = %.4f px/world-unit (native)\n", PXF);

  bakeCellP("bullet_t0_c0", f_b00, 0.36f); bakeCellP("bullet_t0_c1", f_b01, 0.36f);
  bakeCellP("bullet_t0_c2", f_b02, 0.36f); bakeCellP("bullet_t0_c3", f_b03, 0.36f);
  bakeCellP("bullet_t1_c0", f_b10, 0.36f); bakeCellP("bullet_t1_c1", f_b11, 0.36f);
  bakeCellP("bullet_t1_c2", f_b12, 0.36f); bakeCellP("bullet_t1_c3", f_b13, 0.36f);
  bakeCellP("bullet_t2_c0", f_b20, 0.36f); bakeCellP("bullet_t2_c1", f_b21, 0.36f);
  bakeCellP("bullet_t2_c2", f_b22, 0.36f); bakeCellP("bullet_t2_c3", f_b23, 0.36f);
  bakeCellP("bullet_t3_c0", f_b30, 0.36f); bakeCellP("bullet_t3_c1", f_b31, 0.36f);
  bakeCellP("bullet_t3_c2", f_b32, 0.36f); bakeCellP("bullet_t3_c3", f_b33, 0.36f);
  bakeCellP("bullet_t4_c0", f_b40, 0.36f); bakeCellP("bullet_t4_c1", f_b41, 0.36f);
  bakeCellP("bullet_t4_c2", f_b42, 0.36f); bakeCellP("bullet_t4_c3", f_b43, 0.36f);
  bakeCellP("bullet_t5_c0", f_b50, 0.36f); bakeCellP("bullet_t5_c1", f_b51, 0.36f);
  bakeCellP("bullet_t5_c2", f_b52, 0.36f); bakeCellP("bullet_t5_c3", f_b53, 0.36f);
  bakeCellP("bullet_t6_c0", f_b60, 0.36f); bakeCellP("bullet_t6_c1", f_b61, 0.36f);
  bakeCellP("bullet_t6_c2", f_b62, 0.36f); bakeCellP("bullet_t6_c3", f_b63, 0.36f);
  bakeCellP("ika_t0_c0", f_ika00, 0.36f); bakeCellP("ika_t0_c1", f_ika01, 0.36f);
  bakeCellP("ika_t1_c0", f_ika10, 0.36f); bakeCellP("ika_t1_c1", f_ika11, 0.36f);
  bakeCellP("shot_c0", f_shot0, 0.4f); bakeCellP("shot_c1", f_shot1, 0.4f);
  bakeCellP("shot_c2", f_shot2, 0.4f);
  bakeCellP("ship_r0", f_ship0, 0.8f); bakeCellP("ship_r1", f_ship1, 0.8f);
  bakeCellP("ship_r2", f_ship2, 0.8f); bakeCellP("ship_r3", f_ship3, 0.8f);
  bakeCellP("ship_inv", f_shipi, 0.8f);
  bakeCellP("ring_t0", f_ring0, 1.2f); bakeCellP("ring_t1", f_ring1, 1.2f);
  bakeCellP("ring_t2", f_ring2, 1.2f); bakeCellP("ring_t3", f_ring3, 1.2f);
  bakeCellP("ring_t0_dmg", f_ring0d, 1.2f); bakeCellP("ring_t1_dmg", f_ring1d, 1.2f);
  bakeCellP("ring_t2_dmg", f_ring2d, 1.2f); bakeCellP("ring_t3_dmg", f_ring3d, 1.2f);
  bakeCellP("core", f_core, 0.14f); bakeCellP("core_dmg", f_cored, 0.14f);
  bakeCellP("line_unit", f_line, 1.0f);   bakeCellP("line_unit_dmg", f_line_dmg, 1.0f);
  bakeCellP("line_bg0", f_line_bg0, 1.0f); bakeCellP("line_bg1", f_line_bg1, 1.0f);
  bakeCellP("tri_unit",  f_tri,  1.0f);   bakeCellP("tri_unit_dmg",  f_tri_dmg,  1.0f);
  if (argc >= 3) {
    bakeCellP("star_big", f_star_big, 2.0f); bakeCellP("star_small", f_star_small, 1.0f);
    bakeCellP("smoke_big", f_smoke_big, 1.0f); bakeCellP("smoke_small", f_smoke_small, 0.5f);
    bakeTitle();
  }
  for (t = 0; t < 3; t++) for (h2 = 0; h2 < 8; h2++) {
    sprintf(path, "laser_t%d_h%d", t, h2);
    bakeCellP(path, laser_fn[t][h2], 0.41f);
  }

  sprintf(path, "%s/atlas.bin", outDir);
  f = fopen(path, "wb");
  { unsigned int magic = 0x32525241u, n = (unsigned int)nentries;
    fwrite(&magic,4,1,f); fwrite(&atlasW,4,1,f); fwrite(&atlasH,4,1,f); fwrite(&n,4,1,f);
    fwrite(entries, sizeof(Entry), nentries, f);
    fwrite(atlas, 4, atlasW*atlasH, f); }
  fclose(f);
  sprintf(path, "%s/atlas_manifest.txt", outDir);
  f = fopen(path, "w");
  fprintf(f, "# atlas %dx%d, %d cells, PX=%.4f px/world-unit (native game scale)\n",
          atlasW, atlasH, nentries, PXF);
  fprintf(f, "# name x y w h ax ay nominal\n");
  for (i = 0; i < nentries; i++)
    fprintf(f, "%-18s %4d %4d %3d %3d %3d %3d %.4f\n", entries[i].name,
            entries[i].x, entries[i].y, entries[i].w, entries[i].h,
            entries[i].ax, entries[i].ay, entries[i].nominal);
  fclose(f);
  writeBMP("atlas_preview.bmp", atlas, atlasW, atlasH);
  printf("DONE: %d cells, atlas %dx%d\n", nentries, atlasW, atlasH);
  return 0;
}
