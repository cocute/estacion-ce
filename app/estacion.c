/*
 * EstacionCE - Datos de la estacion IALMUDVA4 en la radio del coche
 * Windows CE 6 / 7 (Win32 nativo, ARM). Tambien compila para Windows de PC.
 *
 * Lee el JSON de https://estacion.cocute.workers.dev (formato Weather
 * Underground "observations") y lo pinta a pantalla completa con iconos.
 *
 * Configuracion opcional: "estacion.txt" junto al .exe con la URL en la
 * primera linea (si no existe se usa la URL por defecto).
 *
 * Tocar la pantalla: actualizar.  Boton X: salir.  Refresco cada 60 s.
 *
 * Compilando con -DPREVIEW (Linux + cairo) genera una captura PNG con el
 * mismo codigo de dibujo, para ver como queda sin la radio.
 */

#include <string.h>
#include <stdlib.h>
#include <math.h>

#ifdef PREVIEW
#include <wchar.h>
#include <stdio.h>
#include <cairo/cairo.h>
typedef wchar_t WCHAR;
typedef unsigned long COLORREF;
#define RGB(r,g,b) ((COLORREF)(((r)&255)|(((g)&255)<<8)|(((b)&255)<<16)))
#define GetRValue(c) ((int)((c)&255))
#define GetGValue(c) ((int)(((c)>>8)&255))
#define GetBValue(c) ((int)(((c)>>16)&255))
#else
#include <windows.h>
#include <wininet.h>
#endif

#define PI 3.14159265358979

/* ======================= datos ======================= */

typedef struct {
    WCHAR estacion[32];
    WCHAR lugar[64];
    WCHAR hora[32];
    double temp, sensacion, rocio, humedad;
    double viento, racha, presion;
    double lluviaHoy, lluviaRate;
    double uv, solar, elev;
    int    dir;
    /* resumen que calcula el worker (NADA si no llega: worker antiguo o error) */
    double maxHoy, minHoy, lluviaMes, lluviaAno;
    int    calculando;          /* el worker aun esta sumando la lluvia del año */
} DATOS;

#define NADA (-9999.0)
#define HAY(v) ((v) > NADA + 1)

static DATOS g_d;
static int   g_hayDatos = 0;
static WCHAR g_estado[64] = L"Cargando...";
static WCHAR g_url[512];

/* ======================= capa de dibujo ======================= */
/* Solo primitivas que existen en Windows CE: rectangulos, rectangulos
   redondeados, elipses, poligonos, polilineas y texto. */

#ifdef PREVIEW
static cairo_t *cr;
static void col(COLORREF c)
{ cairo_set_source_rgb(cr, GetRValue(c)/255.0, GetGValue(c)/255.0, GetBValue(c)/255.0); }
static void d_rect(int x, int y, int w, int h, COLORREF c)
{ col(c); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr); }
static void d_rrect(int x, int y, int w, int h, int r, COLORREF c)
{
    col(c); cairo_new_sub_path(cr);
    cairo_arc(cr, x+w-r, y+r, r, -PI/2, 0);   cairo_arc(cr, x+w-r, y+h-r, r, 0, PI/2);
    cairo_arc(cr, x+r, y+h-r, r, PI/2, PI);   cairo_arc(cr, x+r, y+r, r, PI, 3*PI/2);
    cairo_close_path(cr); cairo_fill(cr);
}
static void d_ellipse(int x, int y, int w, int h, COLORREF c)
{
    col(c); cairo_save(cr); cairo_translate(cr, x + w/2.0, y + h/2.0);
    cairo_scale(cr, w/2.0, h/2.0); cairo_arc(cr, 0, 0, 1, 0, 2*PI); cairo_restore(cr); cairo_fill(cr);
}
static void d_ring(int cx, int cy, int r, int t, COLORREF c)
{ col(c); cairo_set_line_width(cr, t); cairo_arc(cr, cx, cy, r, 0, 2*PI); cairo_stroke(cr); }
static void d_poly(const int *px, const int *py, int n, COLORREF c)
{
    int i; col(c); cairo_move_to(cr, px[0], py[0]);
    for (i = 1; i < n; i++) cairo_line_to(cr, px[i], py[i]);
    cairo_close_path(cr); cairo_fill(cr);
}
static void d_line(int x1, int y1, int x2, int y2, int t, COLORREF c)
{
    col(c); cairo_set_line_width(cr, t); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, x1, y1); cairo_line_to(cr, x2, y2); cairo_stroke(cr);
}
static void w2u(const WCHAR *w, char *o)
{
    while (*w) { unsigned c = (unsigned)*w++;
        if (c < 0x80) *o++ = (char)c;
        else if (c < 0x800) { *o++ = (char)(0xC0|(c>>6)); *o++ = (char)(0x80|(c&63)); }
        else { *o++ = (char)(0xE0|(c>>12)); *o++ = (char)(0x80|((c>>6)&63)); *o++ = (char)(0x80|(c&63)); } }
    *o = 0;
}
/* al: 0 izq, 1 centro, 2 dcha */
static void d_text(int x, int y, int w, int h, const WCHAR *s, int alto, int negrita, COLORREF c, int al)
{
    char u[256]; cairo_text_extents_t e; cairo_font_extents_t fe; double tx;
    w2u(s, u);
    cairo_select_font_face(cr, "DejaVu Sans", CAIRO_FONT_SLANT_NORMAL,
                           negrita ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, alto);
    cairo_text_extents(cr, u, &e); cairo_font_extents(cr, &fe);
    tx = al == 0 ? x : al == 1 ? x + (w - e.x_advance)/2 : x + w - e.x_advance;
    col(c); cairo_move_to(cr, tx, y + h/2.0 + (fe.ascent - fe.descent)/2);
    cairo_show_text(cr, u);
}
#else
static HDC g_dc;
static void d_rect(int x, int y, int w, int h, COLORREF c)
{
    RECT r; HBRUSH b = CreateSolidBrush(c);
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    FillRect(g_dc, &r, b); DeleteObject(b);
}
static void selFill(COLORREF c, HBRUSH *b, HGDIOBJ *ob, HGDIOBJ *op)
{
    *b = CreateSolidBrush(c);
    *ob = SelectObject(g_dc, *b);
    *op = SelectObject(g_dc, GetStockObject(NULL_PEN));
}
static void unselFill(HBRUSH b, HGDIOBJ ob, HGDIOBJ op)
{ SelectObject(g_dc, ob); SelectObject(g_dc, op); DeleteObject(b); }
static void d_rrect(int x, int y, int w, int h, int r, COLORREF c)
{ HBRUSH b; HGDIOBJ ob, op; selFill(c, &b, &ob, &op); RoundRect(g_dc, x, y, x+w+1, y+h+1, 2*r, 2*r); unselFill(b, ob, op); }
static void d_ellipse(int x, int y, int w, int h, COLORREF c)
{ HBRUSH b; HGDIOBJ ob, op; selFill(c, &b, &ob, &op); Ellipse(g_dc, x, y, x+w+1, y+h+1); unselFill(b, ob, op); }
static void d_poly(const int *px, const int *py, int n, COLORREF c)
{
    POINT p[64]; int i; HBRUSH b; HGDIOBJ ob, op;
    for (i = 0; i < n && i < 64; i++) { p[i].x = px[i]; p[i].y = py[i]; }
    selFill(c, &b, &ob, &op); Polygon(g_dc, p, i); unselFill(b, ob, op);
}
static void d_ring(int cx, int cy, int r, int t, COLORREF c)
{
    HPEN p = CreatePen(PS_SOLID, t, c);
    HGDIOBJ op = SelectObject(g_dc, p), ob = SelectObject(g_dc, GetStockObject(NULL_BRUSH));
    Ellipse(g_dc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(g_dc, op); SelectObject(g_dc, ob); DeleteObject(p);
}
static void d_line(int x1, int y1, int x2, int y2, int t, COLORREF c)
{
    POINT p[2]; HPEN pen = CreatePen(PS_SOLID, t, c); HGDIOBJ op = SelectObject(g_dc, pen);
    p[0].x = x1; p[0].y = y1; p[1].x = x2; p[1].y = y2;
    Polyline(g_dc, p, 2);
    SelectObject(g_dc, op); DeleteObject(pen);
}
static void d_text(int x, int y, int w, int h, const WCHAR *s, int alto, int negrita, COLORREF c, int al)
{
    LOGFONTW lf; HFONT f; HGDIOBJ of; RECT r;
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -alto; lf.lfWeight = negrita ? FW_BOLD : FW_NORMAL;
    lf.lfQuality = ANTIALIASED_QUALITY; wcscpy(lf.lfFaceName, L"Tahoma");
    f = CreateFontIndirectW(&lf); of = SelectObject(g_dc, f);
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    SetTextColor(g_dc, c); SetBkMode(g_dc, TRANSPARENT);
    DrawTextW(g_dc, s, -1, &r, (al == 0 ? DT_LEFT : al == 1 ? DT_CENTER : DT_RIGHT) |
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(g_dc, of); DeleteObject(f);
}
#endif

/* ---- utilidades comunes de dibujo ---- */

static COLORREF mezcla(COLORREF a, COLORREF b, int t /*0..255*/)
{
    return RGB(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t / 255,
               GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t / 255,
               GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t / 255);
}

/* degradado vertical a base de franjas */
static void d_grad(int x, int y, int w, int h, COLORREF c1, COLORREF c2)
{
    int i, paso = 3;
    for (i = 0; i < h; i += paso)
        d_rect(x, y + i, w, (i + paso > h) ? h - i : paso, mezcla(c1, c2, i * 255 / (h ? h : 1)));
}

/* tarjeta: sombra + fondo redondeado con degradado (bordes redondos simulados) */
static void tarjeta(int x, int y, int w, int h, COLORREF c1, COLORREF c2)
{
    int r = h / 10 > 12 ? 12 : h / 10;
    d_rrect(x + 2, y + 3, w, h, r, RGB(5, 8, 14));          /* sombra */
    d_rrect(x, y, w, 2 * r + 2, r, c1);                      /* esquinas de arriba */
    d_rrect(x, y + h - 2 * r - 2, w, 2 * r + 2, r, c2);      /* esquinas de abajo */
    d_grad(x, y + r, w, h - 2 * r, c1, c2);                  /* cuerpo */
    d_rect(x, y, w, 1, mezcla(c1, RGB(255, 255, 255), 40));  /* brillo superior */
}

/* ======================= iconos ======================= */

static void ico_sol(int cx, int cy, int r, COLORREF c)
{
    int i;
    for (i = 0; i < 8; i++) {
        double a = i * PI / 4;
        d_line(cx + (int)(cos(a) * r * 1.35), cy + (int)(sin(a) * r * 1.35),
               cx + (int)(cos(a) * r * 1.85), cy + (int)(sin(a) * r * 1.85), r / 4 + 1, c);
    }
    d_ellipse(cx - r, cy - r, 2 * r, 2 * r, c);
}

static void ico_nube(int x, int y, int w, COLORREF c)
{
    int h = w * 6 / 10;
    d_ellipse(x, y + h * 45 / 100, w * 45 / 100, h * 55 / 100, c);
    d_ellipse(x + w * 18 / 100, y + h * 10 / 100, w * 50 / 100, h * 75 / 100, c);
    d_ellipse(x + w * 50 / 100, y + h * 30 / 100, w * 45 / 100, h * 65 / 100, c);
    d_rrect(x + w * 15 / 100, y + h * 55 / 100, w * 70 / 100, h * 45 / 100, h / 6, c);
}

static void ico_gota(int cx, int y, int h, COLORREF c)
{
    int w = h * 7 / 10, px[3], py[3];
    px[0] = cx; py[0] = y;
    px[1] = cx - w / 2 + w / 20; py[1] = y + h * 58 / 100;
    px[2] = cx + w / 2 - w / 20; py[2] = y + h * 58 / 100;
    d_poly(px, py, 3, c);
    d_ellipse(cx - w / 2, y + h - w, w, w, c);
}

static void ico_luna(int cx, int cy, int r, COLORREF c, COLORREF fondo)
{
    d_ellipse(cx - r, cy - r, 2 * r, 2 * r, c);
    d_ellipse(cx - r + r * 6 / 10, cy - r - r * 3 / 10, 2 * r, 2 * r, fondo);
}

/* nivel: 0..100 (altura del mercurio) */
static void ico_termometro(int x, int y, int h, COLORREF relleno, int nivel)
{
    int w = h / 3, b = h * 4 / 10, tope;
    d_rrect(x + w / 2 - w / 4 - 2, y - 2, w / 2 + 4, h - b / 2 + 2, w / 4 + 2, RGB(230, 235, 245));
    d_ellipse(x + w / 2 - b / 2 - 2, y + h - b - 2, b + 4, b + 4, RGB(230, 235, 245));
    if (nivel < 5) nivel = 5;
    if (nivel > 100) nivel = 100;
    tope = y + h / 12 + (h * 7 / 10) * (100 - nivel) / 100;
    d_rect(x + w / 2 - w / 8, tope, w / 4 + 1, y + h - b / 2 - tope, relleno);
    d_ellipse(x + w / 2 - b / 2 + 2, y + h - b + 2, b - 4, b - 4, relleno);
}

static void ico_barometro(int cx, int cy, int r, double hpa, COLORREF c)
{
    int i;
    double a;
    d_ring(cx, cy, r, r / 6 + 1, c);
    for (i = 0; i <= 6; i++) {           /* marcas de 960 a 1050 hPa */
        a = PI * 0.75 + i * PI * 1.5 / 6;
        d_line(cx + (int)(cos(a) * r * 0.62), cy + (int)(sin(a) * r * 0.62),
               cx + (int)(cos(a) * r * 0.80), cy + (int)(sin(a) * r * 0.80), 2, c);
    }
    if (hpa < 960) hpa = 960;
    if (hpa > 1050) hpa = 1050;
    a = PI * 0.75 + (hpa - 960) / 90.0 * PI * 1.5;
    d_line(cx, cy, cx + (int)(cos(a) * r * 0.7), cy + (int)(sin(a) * r * 0.7), r / 7 + 2, RGB(255, 120, 90));
    d_ellipse(cx - r / 6, cy - r / 6, r / 3, r / 3, c);
}

static void ico_paraguas(int cx, int y, int w, COLORREF c)
{
    int px[20], py[20], i, n = 0, r = w / 2;
    for (i = 0; i <= 12; i++) {
        double a = PI + i * PI / 12;
        px[n] = cx + (int)(cos(a) * r); py[n] = y + r + (int)(sin(a) * r * 0.85); n++;
    }
    d_poly(px, py, n, c);
    d_line(cx, y + r, cx, y + r + w * 45 / 100, w / 12 + 1, c);
    d_line(cx, y + r + w * 45 / 100, cx - w / 7, y + r + w * 45 / 100, w / 12 + 1, c);
    d_line(cx - w / 7, y + r + w * 45 / 100, cx - w / 7, y + r + w * 35 / 100, w / 12 + 1, c);
}

/* icono del tiempo segun lluvia / radiacion */
static int estadoCielo(void)  /* 0 sol, 1 sol y nubes, 2 nublado, 3 lluvia, 4 noche */
{
    if (g_d.lluviaRate > 0) return 3;
    if (g_d.solar <= 2) return 4;
    if (g_d.solar > 250) return 0;
    if (g_d.solar > 80) return 1;
    return 2;
}

static const WCHAR *textoCielo(int e)
{
    static const WCHAR *t[] = { L"Soleado", L"Sol y nubes", L"Nublado", L"Lloviendo", L"Noche" };
    return t[e];
}

static void ico_cielo(int x, int y, int s, int e, COLORREF fondo)
{
    COLORREF amarillo = RGB(255, 205, 60), blanco = RGB(235, 240, 250), gris = RGB(170, 180, 200);
    switch (e) {
    case 0: ico_sol(x + s / 2, y + s / 2, s * 22 / 100, amarillo); break;
    case 1: ico_sol(x + s * 62 / 100, y + s * 36 / 100, s * 17 / 100, amarillo);
            ico_nube(x, y + s * 32 / 100, s * 80 / 100, blanco); break;
    case 2: ico_nube(x + s * 20 / 100, y + s * 12 / 100, s * 70 / 100, gris);
            ico_nube(x, y + s * 32 / 100, s * 80 / 100, blanco); break;
    case 3: ico_nube(x + s * 5 / 100, y, s * 90 / 100, gris);
            ico_gota(x + s * 25 / 100, y + s * 62 / 100, s * 30 / 100, RGB(90, 170, 255));
            ico_gota(x + s * 50 / 100, y + s * 68 / 100, s * 30 / 100, RGB(90, 170, 255));
            ico_gota(x + s * 75 / 100, y + s * 62 / 100, s * 30 / 100, RGB(90, 170, 255)); break;
    default: ico_luna(x + s / 2, y + s / 2, s * 30 / 100, RGB(240, 230, 170), fondo); break;
    }
}

/* ======================= textos ======================= */

static void catInt(WCHAR *d, int v)
{
    WCHAR t[16]; int i = 0, neg = v < 0;
    if (neg) v = -v;
    do { t[i++] = (WCHAR)(L'0' + v % 10); v /= 10; } while (v);
    if (neg) t[i++] = L'-';
    d += wcslen(d);
    while (i) *d++ = t[--i];
    *d = 0;
}
static void catDec1(WCHAR *d, double v)
{
    int x = (int)(v * 10 + (v < 0 ? -0.5 : 0.5));
    if (x < 0) { wcscat(d, L"-"); x = -x; }
    catInt(d, x / 10); wcscat(d, L"."); catInt(d, x % 10);
}
static int redondo(double v) { return (int)(v + (v < 0 ? -0.5 : 0.5)); }

static const WCHAR *puntoCardinal(int g)
{
    static const WCHAR *n[] = { L"N", L"NNE", L"NE", L"ENE", L"E", L"ESE", L"SE", L"SSE",
                                L"S", L"SSO", L"SO", L"OSO", L"O", L"ONO", L"NO", L"NNO" };
    if (g < 0) return L"-";
    return n[((g * 100 + 1125) / 2250) % 16];
}

static const WCHAR *beaufort(double k)
{
    if (k < 1)  return L"Calma";
    if (k < 6)  return L"Ventolina";
    if (k < 12) return L"Brisa muy d\x00E9" L"bil";
    if (k < 20) return L"Brisa d\x00E9" L"bil";
    if (k < 29) return L"Brisa moderada";
    if (k < 39) return L"Brisa fresca";
    if (k < 50) return L"Brisa fuerte";
    if (k < 62) return L"Viento fuerte";
    if (k < 75) return L"Temporal";
    return L"Temporal fuerte";
}

/* viento tipico del valle del Ebro: cierzo (del noroeste) y bochorno (del sureste) */
static const WCHAR *vientoLocal(COLORREF *c)
{
    if (g_d.dir < 0 || g_d.viento < 5) return NULL;
    if (g_d.dir >= 260 && g_d.dir <= 350) { *c = RGB(130, 215, 255); return L"Cierzo"; }
    if (g_d.dir >= 95 && g_d.dir <= 175)  { *c = RGB(255, 175, 90);  return L"Bochorno"; }
    return NULL;
}

/* colores segun temperatura: c1 arriba, c2 abajo, c texto */
static void coloresTemp(double t, COLORREF *c1, COLORREF *c2, COLORREF *ct)
{
    if (t < 0)       { *c1 = RGB(40, 70, 140);  *c2 = RGB(20, 30, 70);  *ct = RGB(170, 215, 255); }
    else if (t < 12) { *c1 = RGB(30, 90, 140);  *c2 = RGB(18, 38, 66);  *ct = RGB(140, 225, 255); }
    else if (t < 22) { *c1 = RGB(25, 110, 115); *c2 = RGB(16, 44, 58);  *ct = RGB(150, 245, 215); }
    else if (t < 30) { *c1 = RGB(160, 100, 30); *c2 = RGB(70, 36, 22);  *ct = RGB(255, 215, 120); }
    else             { *c1 = RGB(170, 50, 40);  *c2 = RGB(70, 20, 20);  *ct = RGB(255, 170, 140); }
}

/* ======================= pantalla ======================= */

static void pinta(int W, int H)
{
    WCHAR s[128];
    COLORREF fondoCab1 = RGB(32, 62, 112), fondoCab2 = RGB(18, 32, 64);
    COLORREF tarj1 = RGB(36, 46, 68), tarj2 = RGB(24, 30, 46);
    COLORREF gris = RGB(150, 165, 190), blanco = RGB(245, 248, 255);
    int m = W / 70;
    int cab = H * 12 / 100, pie = H * 7 / 100;
    int zy = cab + m, zh = H - cab - pie - 2 * m;
    int izqW = W * 36 / 100;
    int cielo;

    d_grad(0, 0, W, H, RGB(14, 20, 34), RGB(8, 10, 18));

    /* ---------- cabecera ---------- */
    d_grad(0, 0, W, cab, fondoCab1, fondoCab2);
    cielo = g_hayDatos ? estadoCielo() : 1;
    ico_cielo(m, cab * 8 / 100, cab * 85 / 100, cielo, mezcla(fondoCab1, fondoCab2, 120));
    if (g_hayDatos) {
        wcscpy(s, g_d.estacion); wcscat(s, L"  \x00B7  "); wcscat(s, g_d.lugar);
    } else wcscpy(s, L"Estaci\x00F3n meteorol\x00F3gica");
    d_text(m + cab, cab * 6 / 100, W / 2, cab * 55 / 100, s, cab * 34 / 100, 1, blanco, 0);
    d_text(m + cab, cab * 54 / 100, W / 2, cab * 40 / 100, g_hayDatos ? textoCielo(cielo) : g_estado,
           cab * 26 / 100, 0, RGB(190, 210, 240), 0);
    if (g_hayDatos && wcslen(g_d.hora) >= 16) {   /* HH:MM */
        wcsncpy(s, g_d.hora + 11, 5); s[5] = 0;
        d_text(W - cab - m - W / 4, 0, W / 4, cab, s, cab * 46 / 100, 1, blanco, 2);
    }
    /* boton salir */
    d_rrect(W - cab + cab / 10, cab / 10, cab * 8 / 10, cab * 8 / 10, cab / 6, RGB(190, 50, 50));
    d_line(W - cab + cab * 35 / 100, cab * 35 / 100, W - cab * 35 / 100, cab * 65 / 100, cab / 12 + 2, blanco);
    d_line(W - cab * 35 / 100, cab * 35 / 100, W - cab + cab * 35 / 100, cab * 65 / 100, cab / 12 + 2, blanco);

    if (!g_hayDatos) {
        ico_cielo(W / 2 - zh / 6, zy + zh / 6, zh / 3, 2, RGB(14, 20, 34));
        d_text(0, zy + zh * 55 / 100, W, zh / 5, g_estado, zh / 12, 1, blanco, 1);
        d_text(0, H - pie, W, pie, g_url, pie * 45 / 100, 0, gris, 1);
        return;
    }

    /* ---------- temperatura ---------- */
    {
        COLORREF c1, c2, ct;
        int x = m, y = zy, w = izqW, h = zh;
        int th = h * 34 / 100;
        coloresTemp(g_d.temp, &c1, &c2, &ct);
        tarjeta(x, y, w, h, c1, c2);
        d_text(x, y + h * 3 / 100, w, h * 10 / 100, L"TEMPERATURA", h * 5 / 100, 1, mezcla(ct, c1, 90), 1);
        ico_termometro(x + w * 6 / 100, y + h * 18 / 100, th, RGB(255, 90, 80),
                       (int)((g_d.temp + 10) * 2));   /* -10 grados = vacio, 40 = lleno */
        s[0] = 0; catDec1(s, g_d.temp); wcscat(s, L"\x00B0");
        d_text(x + w * 24 / 100, y + h * 12 / 100, w * 72 / 100, th, s, h * 17 / 100, 1, ct, 1);

        /* maxima y minima de hoy: triangulo rojo arriba, azul abajo */
        if (HAY(g_d.maxHoy) && HAY(g_d.minHoy)) {
            int fy = y + h * 44 / 100, fh = h * 11 / 100, t = fh * 36 / 100;
            int x1 = x + w * 26 / 100, x2 = x + w * 62 / 100, px[3], py[3];
            px[0] = x1;         py[0] = fy + fh / 2 + t / 2;
            px[1] = x1 + t;     py[1] = fy + fh / 2 + t / 2;
            px[2] = x1 + t / 2; py[2] = fy + fh / 2 - t / 2;
            d_poly(px, py, 3, RGB(255, 110, 90));
            s[0] = 0; catDec1(s, g_d.maxHoy); wcscat(s, L"\x00B0");
            d_text(x1 + t + t / 2, fy, x2 - x1 - t, fh, s, fh * 62 / 100, 1, blanco, 0);
            px[0] = x2;         py[0] = fy + fh / 2 - t / 2;
            px[1] = x2 + t;     py[1] = fy + fh / 2 - t / 2;
            px[2] = x2 + t / 2; py[2] = fy + fh / 2 + t / 2;
            d_poly(px, py, 3, RGB(110, 180, 255));
            s[0] = 0; catDec1(s, g_d.minHoy); wcscat(s, L"\x00B0");
            d_text(x2 + t + t / 2, fy, x + w - x2 - t, fh, s, fh * 62 / 100, 1, blanco, 0);
        }

        /* pastillas sensacion / rocio */
        {
            int py = y + h * 60 / 100, ph = h * 16 / 100, pw = w - 2 * (w * 7 / 100), px = x + w * 7 / 100;
            COLORREF pc = mezcla(c2, RGB(0, 0, 0), 60);
            d_rrect(px, py, pw, ph, ph / 2, pc);
            ico_termometro(px + ph / 3, py + ph * 18 / 100, ph * 64 / 100, RGB(255, 170, 80),
                           (int)((g_d.sensacion + 10) * 2));
            d_text(px + ph, py, pw * 55 / 100, ph, L"Sensaci\x00F3n", ph * 30 / 100, 0, RGB(210, 220, 235), 0);
            s[0] = 0; catDec1(s, g_d.sensacion); wcscat(s, L"\x00B0");
            d_text(px, py, pw - ph / 3, ph, s, ph * 42 / 100, 1, blanco, 2);

            py += ph + h * 4 / 100;
            d_rrect(px, py, pw, ph, ph / 2, pc);
            ico_gota(px + ph / 2, py + ph * 18 / 100, ph * 64 / 100, RGB(110, 190, 255));
            d_text(px + ph, py, pw * 55 / 100, ph, L"Roc\x00EDo", ph * 30 / 100, 0, RGB(210, 220, 235), 0);
            s[0] = 0; catDec1(s, g_d.rocio); wcscat(s, L"\x00B0");
            d_text(px, py, pw - ph / 3, ph, s, ph * 42 / 100, 1, blanco, 2);
        }
    }

    /* ---------- viento ---------- */
    {
        int x = 2 * m + izqW, w = W - x - m, y = zy, h = zh * 44 / 100;
        int r = h * 36 / 100, cx = x + h / 2 + m / 2, cy = y + h / 2;
        int i;
        COLORREF verde = RGB(120, 235, 170);
        COLORREF cr2 = g_d.racha >= 60 ? RGB(255, 100, 80) : g_d.racha >= 40 ? RGB(255, 190, 80) : verde;
        tarjeta(x, y, w, h, tarj1, tarj2);

        /* rosa de los vientos */
        d_ellipse(cx - r, cy - r, 2 * r, 2 * r, RGB(16, 22, 36));
        d_ring(cx, cy, r, 3, RGB(80, 100, 140));
        for (i = 0; i < 16; i++) {
            double a = i * PI / 8 - PI / 2;
            int l = (i % 4 == 0) ? r / 5 : r / 10;
            d_line(cx + (int)(cos(a) * (r - l)), cy + (int)(sin(a) * (r - l)),
                   cx + (int)(cos(a) * (r - 2)), cy + (int)(sin(a) * (r - 2)), 2, RGB(110, 130, 170));
        }
        d_text(cx - r / 4, cy - r * 82 / 100, r / 2, r / 3, L"N", r / 5, 1, RGB(255, 120, 100), 1);
        d_text(cx - r / 4, cy + r * 48 / 100, r / 2, r / 3, L"S", r / 5, 1, gris, 1);
        d_text(cx + r * 46 / 100, cy - r / 6, r / 2, r / 3, L"E", r / 5, 1, gris, 1);
        d_text(cx - r * 96 / 100, cy - r / 6, r / 2, r / 3, L"O", r / 5, 1, gris, 1);
        if (g_d.dir >= 0) {
            /* flecha: indica hacia donde sopla (viene del punto cardinal mostrado) */
            double a = (g_d.dir + 180) * PI / 180 - PI / 2, p = a + PI / 2;
            int px[4], py[4], L = r * 70 / 100, A = r / 4;
            int tx = cx + (int)(cos(a) * L), ty = cy + (int)(sin(a) * L);
            int bx = cx - (int)(cos(a) * L * 0.8), by = cy - (int)(sin(a) * L * 0.8);
            d_line(bx, by, cx + (int)(cos(a) * (L - A)), cy + (int)(sin(a) * (L - A)), r / 9 + 2, verde);
            px[0] = tx; py[0] = ty;
            px[1] = cx + (int)(cos(a) * (L - A) + cos(p) * A * 0.6); py[1] = cy + (int)(sin(a) * (L - A) + sin(p) * A * 0.6);
            px[2] = cx + (int)(cos(a) * (L - A) - cos(p) * A * 0.6); py[2] = cy + (int)(sin(a) * (L - A) - sin(p) * A * 0.6);
            d_poly(px, py, 3, verde);
            d_ellipse(bx - r / 10, by - r / 10, r / 5, r / 5, verde);
        }

        /* datos */
        {
            int tx = cx + r + m * 2, tw = x + w - tx - m;
            d_text(tx, y + h * 6 / 100, tw, h * 18 / 100, L"VIENTO", h * 9 / 100, 1, gris, 0);
            s[0] = 0; catInt(s, redondo(g_d.viento));
            {
                int ux = tx + (int)wcslen(s) * h * 19 / 100 + h / 20;   /* justo detras del numero */
                d_text(tx, y + h * 22 / 100, tw, h * 34 / 100, s, h * 30 / 100, 1, verde, 0);
                wcscpy(s, L"km/h del "); wcscat(s, puntoCardinal(g_d.dir));
                d_text(ux, y + h * 26 / 100, x + w - ux - m, h * 34 / 100, s, h * 12 / 100, 1, blanco, 0);
            }
            {
                COLORREF cl = RGB(200, 215, 235);
                const WCHAR *loc = vientoLocal(&cl);
                if (loc) { wcscpy(s, loc); wcscat(s, L"  \x00B7  "); wcscat(s, beaufort(g_d.viento)); }
                else wcscpy(s, beaufort(g_d.viento));
                d_text(tx, y + h * 55 / 100, tw, h * 18 / 100, s, h * 10 / 100, loc != NULL, cl, 0);
            }
            wcscpy(s, L"Racha  "); catInt(s, redondo(g_d.racha)); wcscat(s, L" km/h");
            d_rrect(tx, y + h * 75 / 100, tw, h * 18 / 100, h * 9 / 100, RGB(16, 22, 36));
            d_text(tx + h / 12, y + h * 75 / 100, tw, h * 18 / 100, s, h * 10 / 100, 1, cr2, 0);
        }
    }

    /* ---------- 4 tarjetas pequeñas ---------- */
    {
        int x0 = 2 * m + izqW, wT = W - x0 - m;
        int y0 = zy + zh * 44 / 100 + m, hT = zy + zh - y0;
        int cw = (wT - m) / 2, ch = (hT - m) / 2;
        int k;
        for (k = 0; k < 4; k++) {
            int x = x0 + (k % 2) * (cw + m), y = y0 + (k / 2) * (ch + m);
            int lluviaLarga = (k == 2 && (HAY(g_d.lluviaMes) || g_d.calculando));
            int ic = lluviaLarga ? ch * 48 / 100 : ch * 62 / 100;   /* tamaño icono */
            int ix = x + ch * 12 / 100, iy = lluviaLarga ? y + ch * 10 / 100 : y + (ch - ic) / 2;
            int tx = x + ch * 12 / 100 + ic + ch / 10, tw = x + cw - tx - ch / 10;
            const WCHAR *tit = L"";
            COLORREF cv = blanco;
            int barra = -1;                            /* 0..1000 */
            COLORREF cb = blanco;
            tarjeta(x, y, cw, ch, tarj1, tarj2);
            s[0] = 0;
            switch (k) {
            case 0:
                tit = L"Humedad";
                ico_gota(ix + ic / 2, iy, ic, RGB(90, 170, 255));
                catInt(s, redondo(g_d.humedad)); wcscat(s, L" %");
                cv = RGB(140, 200, 255); barra = (int)(g_d.humedad * 10); cb = RGB(90, 170, 255);
                break;
            case 1:
                tit = L"Presi\x00F3n";
                ico_barometro(ix + ic / 2, iy + ic / 2, ic / 2, g_d.presion, RGB(200, 210, 230));
                catInt(s, redondo(g_d.presion)); wcscat(s, L" hPa");
                break;
            case 2:
                tit = g_d.lluviaRate > 0 ? L"Lloviendo" : L"Lluvia hoy";
                ico_paraguas(ix + ic / 2, iy + ic / 10, ic * 85 / 100,
                             g_d.lluviaHoy > 0 ? RGB(90, 170, 255) : RGB(130, 150, 190));
                catDec1(s, g_d.lluviaHoy); wcscat(s, L" mm");
                cv = g_d.lluviaHoy > 0 ? RGB(140, 200, 255) : blanco;
                break;
            case 3: {
                COLORREF cuv = g_d.uv < 3 ? RGB(110, 210, 110) : g_d.uv < 6 ? RGB(250, 210, 60) :
                               g_d.uv < 8 ? RGB(255, 150, 50) : g_d.uv < 11 ? RGB(235, 70, 60) : RGB(170, 90, 220);
                tit = L"Sol";
                ico_sol(ix + ic / 2, iy + ic / 2, ic * 26 / 100, RGB(255, 205, 60));
                catInt(s, redondo(g_d.solar)); wcscat(s, L" W/m\x00B2");
                cv = RGB(255, 220, 120);
                barra = (int)(g_d.uv * 1000 / 11); if (barra > 1000) barra = 1000;
                cb = cuv;
                break; }
            }
            if (lluviaLarga) {
                d_text(tx, y + ch * 4 / 100, tw, ch * 26 / 100, tit, ch * 16 / 100, 0, gris, 0);
                d_text(tx, y + ch * 28 / 100, tw, ch * 34 / 100, s, ch * 24 / 100, 1, cv, 0);
            } else {
                d_text(tx, y + ch * 8 / 100, tw, ch * 28 / 100, tit, ch * 17 / 100, 0, gris, 0);
                d_text(tx, y + ch * 34 / 100, tw, ch * 36 / 100, s, ch * 25 / 100, 1, cv, 0);
            }
            if (lluviaLarga) {
                /* franja de abajo: lluvia del mes y del año */
                int by = y + ch * 68 / 100, bh = ch * 26 / 100, bx = x + ch / 10, bw = cw - ch / 5;
                d_rrect(bx, by, bw, bh, bh / 2, RGB(16, 22, 36));
                s[0] = 0;
                if (HAY(g_d.lluviaMes)) { wcscat(s, L"Mes "); catDec1(s, g_d.lluviaMes); }
                wcscat(s, L"   A\x00F1o ");
                if (HAY(g_d.lluviaAno)) { catDec1(s, g_d.lluviaAno); wcscat(s, L" mm"); }
                else wcscat(s, L"calculando...");
                d_text(bx, by, bw, bh, s, bh * 55 / 100, 1, RGB(140, 200, 255), 1);
            }
            if (k == 3) {
                WCHAR u[16]; u[0] = 0; wcscat(u, L"UV "); catInt(u, redondo(g_d.uv));
                d_text(tx, y + ch * 8 / 100, tw, ch * 28 / 100, u, ch * 17 / 100, 1, cb, 2);
            }
            if (barra >= 0) {
                int bx = tx, by = y + ch * 76 / 100, bw = tw, bh = ch / 10 + 2;
                d_rrect(bx, by, bw, bh, bh / 2, RGB(16, 22, 36));
                if (barra > 0) d_rrect(bx, by, bw * barra / 1000 < bh ? bh : bw * barra / 1000, bh, bh / 2, cb);
            }
        }
    }

    /* ---------- pie ---------- */
    s[0] = 0;
    wcscat(s, g_estado); wcscat(s, L"  \x00B7  Toca la pantalla para actualizar  \x00B7  Altitud ");
    catInt(s, redondo(g_d.elev)); wcscat(s, L" m");
    d_text(0, H - pie, W, pie, s, pie * 42 / 100, 0, RGB(120, 132, 155), 1);
}

/* ======================= PREVIEW (Linux) ======================= */
#ifdef PREVIEW
int main(int argc, char **argv)
{
    int W = argc > 1 ? atoi(argv[1]) : 800, H = argc > 2 ? atoi(argv[2]) : 480;
    cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H);
    cr = cairo_create(sf);
    wcscpy(g_d.estacion, L"IALMUDVA4"); wcscpy(g_d.lugar, L"Almud\x00E9var");
    wcscpy(g_d.hora, L"2026-12-10 15:40:50");
    g_d.temp = 13.7; g_d.sensacion = 13.7; g_d.rocio = 6.3; g_d.humedad = 61;
    g_d.viento = 28.1; g_d.racha = 31.3; g_d.presion = 1018.9; g_d.lluviaHoy = 0; g_d.lluviaRate = 0;
    g_d.uv = 0; g_d.solar = 95.4; g_d.elev = 437.1; g_d.dir = 306;
    g_d.maxHoy = 15.2; g_d.minHoy = 2.1; g_d.lluviaMes = 12.4; g_d.lluviaAno = 345.6;
    if (argc > 4) { /* variante: lluvia */
        g_d.temp = 4.2; g_d.sensacion = 0.8; g_d.rocio = 3.1; g_d.humedad = 93; g_d.viento = 42;
        g_d.racha = 63; g_d.presion = 998; g_d.lluviaHoy = 7.4; g_d.lluviaRate = 1.2; g_d.solar = 30; g_d.dir = 135;
        g_d.maxHoy = 6.8; g_d.minHoy = 1.9; g_d.lluviaMes = 41.0; g_d.lluviaAno = NADA; g_d.calculando = 1;
    }
    g_hayDatos = 1; wcscpy(g_estado, L"Actualizado");
    pinta(W, H);
    cairo_surface_write_to_png(sf, argc > 3 ? argv[3] : "captura.png");
    return 0;
}
#else

/* ======================= red y JSON ======================= */

#define URL_DEFECTO_HTTP  L"http://estacion.cocute.workers.dev/"
#define URL_DEFECTO_HTTPS L"https://estacion.cocute.workers.dev/"
#define ID_TIMER    1
#define REFRESCO_MS 60000
#define TAM_BUF     16384

static HWND g_hwnd;
static volatile LONG g_ocupado = 0;

static const char *buscaClave(const char *json, const char *clave)
{
    char patron[64];
    const char *p;
    strcpy(patron, "\""); strcat(patron, clave); strcat(patron, "\"");
    p = strstr(json, patron);
    if (!p) return NULL;
    p += strlen(patron);
    while (*p == ' ' || *p == ':' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}
static double jsonNum(const char *json, const char *clave, double defecto)
{
    const char *p = buscaClave(json, clave);
    if (!p || strncmp(p, "null", 4) == 0) return defecto;
    return atof(p);
}
static void jsonTexto(const char *json, const char *clave, WCHAR *dst, int max)
{
    char tmp[128]; int i = 0;
    const char *p = buscaClave(json, clave);
    dst[0] = 0;
    if (!p || *p != '"') return;
    p++;
    while (*p && *p != '"' && i < (int)sizeof(tmp) - 1) tmp[i++] = *p++;
    tmp[i] = 0;
    MultiByteToWideChar(CP_UTF8, 0, tmp, -1, dst, max);
}

static int descarga(const WCHAR *url, char *buf, int max)
{
    HINTERNET hNet, hUrl;
    DWORD leidos, total = 0;
    hNet = InternetOpenW(L"EstacionCE/1.1", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hNet) return 0;
    hUrl = InternetOpenUrlW(hNet, url, L"Accept: application/json\r\n", (DWORD)-1,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE, 0);
    if (!hUrl) { InternetCloseHandle(hNet); return 0; }
    while (total < (DWORD)max - 1 &&
           InternetReadFile(hUrl, buf + total, max - 1 - total, &leidos) && leidos > 0)
        total += leidos;
    buf[total] = 0;
    InternetCloseHandle(hUrl);
    InternetCloseHandle(hNet);
    return total > 0 && strstr(buf, "observations") != NULL;
}

static DWORD WINAPI hiloDescarga(LPVOID p)
{
    static char buf[TAM_BUF];
    const char *m;
    int ok;
    (void)p;
    ok = descarga(g_url, buf, TAM_BUF);
    if (!ok && wcscmp(g_url, URL_DEFECTO_HTTP) == 0)
        ok = descarga(URL_DEFECTO_HTTPS, buf, TAM_BUF);
    if (ok) {
        DATOS d;
        memset(&d, 0, sizeof(d));
        jsonTexto(buf, "stationID", d.estacion, 32);
        jsonTexto(buf, "neighborhood", d.lugar, 64);
        jsonTexto(buf, "obsTimeLocal", d.hora, 32);
        d.humedad = jsonNum(buf, "humidity", 0);
        d.dir     = (int)jsonNum(buf, "winddir", -1);
        d.uv      = jsonNum(buf, "uv", 0);
        d.solar   = jsonNum(buf, "solarRadiation", 0);
        m = strstr(buf, "\"metric\"");
        if (!m) m = buf;
        d.temp       = jsonNum(m, "temp", 0);
        d.rocio      = jsonNum(m, "dewpt", 0);
        d.viento     = jsonNum(m, "windSpeed", 0);
        d.racha      = jsonNum(m, "windGust", 0);
        d.presion    = jsonNum(m, "pressure", 0);
        d.lluviaRate = jsonNum(m, "precipRate", 0);
        d.lluviaHoy  = jsonNum(m, "precipTotal", 0);
        d.elev       = jsonNum(m, "elev", 0);
        d.maxHoy     = jsonNum(buf, "maxHoy", NADA);
        d.minHoy     = jsonNum(buf, "minHoy", NADA);
        d.lluviaMes  = jsonNum(buf, "lluviaMes", NADA);
        d.lluviaAno  = jsonNum(buf, "lluviaAno", NADA);
        d.calculando = jsonNum(buf, "calculando", 0) > 0;
        d.sensacion  = (d.temp < 15) ? jsonNum(m, "windChill", d.temp)
                                     : jsonNum(m, "heatIndex", d.temp);
        g_d = d;
        g_hayDatos = 1;
        wcscpy(g_estado, L"Actualizado");
    } else {
        wcscpy(g_estado, g_hayDatos ? L"Sin conexi\x00F3n - datos antiguos"
                                    : L"Sin conexi\x00F3n a internet");
    }
    InterlockedExchange(&g_ocupado, 0);
    InvalidateRect(g_hwnd, NULL, FALSE);
    return 0;
}

static void actualizar(void)
{
    HANDLE h;
    if (InterlockedExchange(&g_ocupado, 1)) return;
    wcscpy(g_estado, L"Actualizando...");
    InvalidateRect(g_hwnd, NULL, FALSE);
    h = CreateThread(NULL, 0, hiloDescarga, NULL, 0, NULL);
    if (h) CloseHandle(h); else InterlockedExchange(&g_ocupado, 0);
}

static void leeConfig(void)
{
    WCHAR ruta[MAX_PATH], *barra;
    HANDLE f;
    char linea[512];
    DWORD n = 0;
    int i;
    wcscpy(g_url, URL_DEFECTO_HTTP);
    GetModuleFileNameW(NULL, ruta, MAX_PATH);
    barra = wcsrchr(ruta, L'\\');
    if (!barra) return;
    wcscpy(barra + 1, L"estacion.txt");
    f = CreateFileW(ruta, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    if (ReadFile(f, linea, sizeof(linea) - 1, &n, NULL) && n > 0) {
        linea[n] = 0;
        for (i = 0; linea[i]; i++)
            if (linea[i] == '\r' || linea[i] == '\n') { linea[i] = 0; break; }
        if (strncmp(linea, "http", 4) == 0)
            MultiByteToWideChar(CP_UTF8, 0, linea, -1, g_url, 512);
    }
    CloseHandle(f);
}

/* ======================= ventana ======================= */

static LRESULT CALLBACK WndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        SetTimer(hw, ID_TIMER, REFRESCO_MS, NULL);
        return 0;
    case WM_TIMER:
        actualizar();
        return 0;
    case WM_LBUTTONUP: {
        RECT rc;
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp), cab;
        GetClientRect(hw, &rc);
        cab = rc.bottom * 12 / 100;
        if (x > rc.right - cab && y < cab) DestroyWindow(hw);
        else actualizar();
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) DestroyWindow(hw); else actualizar();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT rc;
        HDC dc = BeginPaint(hw, &ps), mem;
        HBITMAP bmp, old;
        GetClientRect(hw, &rc);
        mem = CreateCompatibleDC(dc);          /* doble buffer: sin parpadeo */
        bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        old = (HBITMAP)SelectObject(mem, bmp);
        g_dc = mem;
        pinta(rc.right, rc.bottom);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hw, &ps);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hw, ID_TIMER);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hw, msg, wp, lp);
}

#ifdef UNDER_CE
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmd, int show)
#else
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmd, int show)
#endif
{
    WNDCLASSW wc;
    MSG msg;
    HWND prev;
    int W = GetSystemMetrics(SM_CXSCREEN), H = GetSystemMetrics(SM_CYSCREEN);
    (void)hPrev; (void)cmd;
    prev = FindWindowW(L"EstacionCE", NULL);
    if (prev) { SetForegroundWindow(prev); return 0; }
    leeConfig();
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));   /* icono de estacion.rc */
    wc.lpszClassName = L"EstacionCE";
    RegisterClassW(&wc);
#ifndef UNDER_CE
    /* en el PC: ventana del tamaño de una radio de 7" para probar */
    {
        RECT r; r.left = 0; r.top = 0; r.right = 800; r.bottom = 480;
        AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
        g_hwnd = CreateWindowExW(0, L"EstacionCE", L"Estaci\x00F3n IALMUDVA4",
                                 WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE,
                                 CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                                 NULL, NULL, hInst, NULL);
    }
#else
    g_hwnd = CreateWindowExW(WS_EX_TOPMOST, L"EstacionCE", L"Estacion", WS_POPUP | WS_VISIBLE,
                             0, 0, W, H, NULL, NULL, hInst, NULL);
#endif
    if (!g_hwnd) return 1;
    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);
    actualizar();
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
#endif
