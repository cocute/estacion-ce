#!/usr/bin/env python3
"""Genera el icono de la app (app/estacion.ico) y una vista previa (herramientas/icono.png).

Dibuja una estación meteorológica: mástil con anemómetro de cazoletas y veleta,
garita del termómetro, sol y campo verde.

Uso:  python3 herramientas/icono.py      (necesita Pillow: pip install pillow)

El .ico lleva cada tamaño en dos versiones BMP clásicas (32 bits con transparencia
y 24 bits con máscara) para que Windows CE 7 lo entienda; nada de PNG dentro del .ico.
"""
import math
import os
import struct
from PIL import Image, ImageDraw

AQUI = os.path.dirname(os.path.abspath(__file__))
RAIZ = os.path.dirname(AQUI)
TAMANOS = [16, 24, 32, 48, 64]
S = 8          # sobremuestreo para bordes suaves
B = 256        # el dibujo se hace en una rejilla de 256x256


def dibujo(px):
    """Dibuja el icono a tamaño px (con sobremuestreo) y lo devuelve RGBA."""
    n = px * S
    k = n / B                      # factor de escala rejilla -> píxeles
    img = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    pequeno = px <= 24             # en tamaños muy pequeños se simplifica

    def P(*v):
        return [round(x * k) for x in v]

    def W(w):
        return max(1, round(w * k))

    # --- fondo: cuadrado redondeado con cielo degradado ---
    cielo = Image.new("RGBA", (n, n))
    cd = ImageDraw.Draw(cielo)
    for y in range(n):
        t = y / n
        r = round(0x5A + (0x1C - 0x5A) * t)
        g = round(0xB4 + (0x5C - 0xB4) * t)
        b = round(0xF0 + (0xB0 - 0xF0) * t)
        cd.line([(0, y), (n, y)], fill=(r, g, b, 255))
    mascara = Image.new("L", (n, n), 0)
    ImageDraw.Draw(mascara).rounded_rectangle(P(4, 4, 252, 252), radius=W(44), fill=255)
    img.paste(cielo, (0, 0), mascara)

    # --- sol (arriba a la izquierda) ---
    sol = (0xFF, 0xD2, 0x2E, 255)
    cx, cy, r = 58, 60, 24
    if not pequeno:
        for i in range(8):
            a = i * math.pi / 4 + math.pi / 8
            d.line(P(cx + math.cos(a) * 31, cy + math.sin(a) * 31,
                     cx + math.cos(a) * 42, cy + math.sin(a) * 42), fill=sol, width=W(8))
    else:
        r = 30
    d.ellipse(P(cx - r, cy - r, cx + r, cy + r), fill=sol)

    # --- campo verde (recortado por el cuadrado redondeado) ---
    campo = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    ImageDraw.Draw(campo).ellipse(P(-60, 200, 316, 384), fill=(0x4C, 0xA8, 0x3A, 255))
    img.paste(campo, (0, 0), Image.composite(campo, Image.new("RGBA", (n, n)), mascara).split()[3])

    oscuro = (0x23, 0x2B, 0x38, 255)
    blanco = (0xFF, 0xFF, 0xFF, 255)
    rojo = (0xE5, 0x39, 0x35, 255)
    mx = 150                         # eje del mástil

    # --- mástil ---
    d.rectangle(P(mx - 9, 52, mx + 9, 230), fill=oscuro)
    d.rectangle(P(mx - 4, 56, mx + 4, 230), fill=(0xE6, 0xEA, 0xEF, 255))

    # --- anemómetro: brazo, buje y dos cazoletas (una abierta arriba, otra abajo: gira) ---
    ay = 46
    d.rectangle(P(mx - 50, ay - 5, mx + 50, ay + 5), fill=oscuro)
    d.ellipse(P(mx - 13, ay - 13, mx + 13, ay + 13), fill=oscuro)
    d.pieslice(P(mx - 72, ay - 22, mx - 28, ay + 22), 0, 180, fill=oscuro)     # abierta arriba
    d.pieslice(P(mx + 28, ay - 22, mx + 72, ay + 22), 180, 360, fill=oscuro)   # abierta abajo

    # --- veleta a la derecha del mástil ---
    if not pequeno:
        vy = 100
        d.rectangle(P(mx, vy - 4, 212, vy + 4), fill=oscuro)
        d.polygon(P(206, vy - 16, 234, vy, 206, vy + 16), fill=rojo)           # punta de flecha
        d.polygon(P(162, vy - 18, 184, vy, 162, vy + 18, 172, vy), fill=rojo)  # cola

    # --- garita del termómetro (caja blanca con lamas y tejadillo) ---
    gx0, gx1, gy0, gy1 = 62, 130, 136, 196
    if pequeno:
        gx0, gx1, gy0, gy1 = 46, 128, 128, 200
    d.polygon(P(gx0 - 12, gy0 + 2, (gx0 + gx1) / 2, gy0 - 26, gx1 + 12, gy0 + 2), fill=oscuro)
    d.rectangle(P(gx0, gy0, gx1, gy1), fill=oscuro)
    d.rectangle(P(gx0 + 6, gy0 + 6, gx1 - 6, gy1 - 6), fill=blanco)
    if not pequeno:
        for y in range(gy0 + 16, gy1 - 6, 13):
            d.line(P(gx0 + 6, y, gx1 - 6, y), fill=(0x9A, 0xA6, 0xB4, 255), width=W(5))
    d.rectangle(P(gx0 + 10, gy1, gx0 + 18, 226), fill=oscuro)
    d.rectangle(P(gx1 - 18, gy1, gx1 - 10, 226), fill=oscuro)

    # contorno fino del cuadrado
    d.rounded_rectangle(P(4, 4, 252, 252), radius=W(44), outline=(0x10, 0x30, 0x60, 255), width=W(5))

    return img.resize((px, px), Image.LANCZOS)


def entrada_bmp(img, bpp):
    """Bitmap de icono (cabecera + colores de abajo arriba + máscara AND)."""
    w, h = img.size
    px = img.load()
    filas = []
    for y in range(h - 1, -1, -1):
        fila = bytearray()
        for x in range(w):
            r, g, b, a = px[x, y]
            if bpp == 32:
                fila += bytes((b, g, r, a))
            else:
                fila += bytes((b, g, r) if a >= 128 else (0, 0, 0))
        while len(fila) % 4:
            fila.append(0)
        filas.append(bytes(fila))
    masc = []
    for y in range(h - 1, -1, -1):
        bits = bytearray((w + 31) // 32 * 4)
        for x in range(w):
            if px[x, y][3] < 128:
                bits[x // 8] |= 0x80 >> (x % 8)
        masc.append(bytes(bits))
    cab = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, bpp, 0,
                      len(b"".join(filas)) + len(b"".join(masc)), 0, 0, 0, 0)
    return cab + b"".join(filas) + b"".join(masc)


def escribe_ico(ruta, imagenes):
    entradas = []
    for img in imagenes:
        for bpp in (32, 24):
            entradas.append((img.size[0], bpp, entrada_bmp(img, bpp)))
    salida = struct.pack("<HHH", 0, 1, len(entradas))
    pos = 6 + 16 * len(entradas)
    datos = b""
    for tam, bpp, bmp in entradas:
        salida += struct.pack("<BBBBHHII", tam % 256, tam % 256, 0, 0, 1, bpp, len(bmp), pos)
        pos += len(bmp)
        datos += bmp
    with open(ruta, "wb") as f:
        f.write(salida + datos)


if __name__ == "__main__":
    imgs = [dibujo(t) for t in TAMANOS]
    escribe_ico(os.path.join(RAIZ, "app", "estacion.ico"), imgs)
    # vista previa: icono grande y los tamaños reales
    grande = dibujo(256)
    hoja = Image.new("RGBA", (256 + 24 + 64, 256), (255, 255, 255, 255))
    hoja.paste(grande, (0, 0), grande)
    y = 0
    for img in imgs:
        hoja.paste(img, (256 + 16, y), img)
        y += img.size[1] + 8
    hoja.save(os.path.join(AQUI, "icono.png"))
    print("app/estacion.ico y herramientas/icono.png generados")
