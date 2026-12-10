// Worker de Cloudflare: estacion.cocute.workers.dev
//
//   /                         -> datos de IALMUDVA4 (como hasta ahora)
//   /?id=IZARAGOZ123          -> datos de cualquier estacion de Weather Underground
//   /cerca?lat=42.04&lon=-0.58 -> estaciones cercanas (JSON)
//   /cerca?lat=..&lon=..&formato=texto -> lo mismo en texto sencillo: ID;Nombre;km por linea
//
// La clave de la API NO va en el codigo: se guarda como variable secreta WU_KEY
// (Workers > tu worker > Settings > Variables and Secrets > Add > Secret).
// Cada respuesta se guarda 90 s en la cache de Cloudflare para no gastar consultas.

const ESTACION_POR_DEFECTO = "IALMUDVA4";
const CACHE_SEGUNDOS = 90;

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);

    if (request.method === "OPTIONS") return new Response(null, { headers: cors() });
    if (!env.WU_KEY) return error("Falta la variable secreta WU_KEY en el worker", 500);

    // ¿ya lo tenemos en cache?
    const cache = caches.default;
    const claveCache = new Request(url.toString(), { method: "GET" });
    const enCache = await cache.match(claveCache);
    if (enCache) return enCache;

    let respuesta;
    try {
      if (url.pathname === "/cerca") respuesta = await cerca(url, env);
      else respuesta = await estacion(url, env);
    } catch (e) {
      return error("Error consultando Weather Underground: " + e.message, 502);
    }

    if (respuesta.status === 200) ctx.waitUntil(cache.put(claveCache, respuesta.clone()));
    return respuesta;
  },
};

async function estacion(url, env) {
  const id = (url.searchParams.get("id") || ESTACION_POR_DEFECTO).trim().toUpperCase();
  if (!/^[A-Z0-9]{3,24}$/.test(id)) return error("Identificador de estación no válido", 400);

  const api = "https://api.weather.com/v2/pws/observations/current" +
    `?stationId=${id}&format=json&units=m&numericPrecision=decimal&apiKey=${env.WU_KEY}`;
  const r = await fetch(api);
  if (r.status === 204) return error(`La estación ${id} no tiene datos ahora mismo`, 404);
  if (!r.ok) return error(`Weather Underground respondió ${r.status}`, r.status);
  return json(await r.text());
}

async function cerca(url, env) {
  const lat = parseFloat(url.searchParams.get("lat"));
  const lon = parseFloat(url.searchParams.get("lon"));
  if (!isFinite(lat) || !isFinite(lon)) return error("Faltan lat y lon", 400);

  const api = "https://api.weather.com/v3/location/near" +
    `?geocode=${lat.toFixed(3)},${lon.toFixed(3)}&product=pws&format=json&apiKey=${env.WU_KEY}`;
  const r = await fetch(api);
  if (!r.ok) return error(`Weather Underground respondió ${r.status}`, r.status);
  const d = (await r.json()).location || {};

  const lista = (d.stationId || []).map((id, i) => ({
    id,
    nombre: (d.stationName || [])[i] || id,
    km: (d.distanceKm || [])[i],
    lat: (d.latitude || [])[i],
    lon: (d.longitude || [])[i],
  }));

  if (url.searchParams.get("formato") === "texto") {
    // pensado para la radio: una estacion por linea, sin JSON
    const txt = lista.map(e => `${e.id};${e.nombre.replace(/;/g, ",")};${e.km}`).join("\r\n");
    return new Response(txt, { headers: { ...cors(), "Content-Type": "text/plain; charset=utf-8",
                                           "Cache-Control": `max-age=${CACHE_SEGUNDOS}` } });
  }
  return json(JSON.stringify({ estaciones: lista }));
}

function json(cuerpo) {
  return new Response(cuerpo, { headers: { ...cors(), "Content-Type": "application/json; charset=utf-8",
                                           "Cache-Control": `max-age=${CACHE_SEGUNDOS}` } });
}

function error(msg, status) {
  return new Response(JSON.stringify({ error: msg }), {
    status, headers: { ...cors(), "Content-Type": "application/json; charset=utf-8" } });
}

function cors() {
  return { "Access-Control-Allow-Origin": "*", "Access-Control-Allow-Methods": "GET, OPTIONS" };
}
