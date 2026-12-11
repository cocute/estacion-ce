// Worker de Cloudflare: estacion.cocute.workers.dev
//
//   /                         -> datos de IALMUDVA4 (como hasta ahora) + bloque "resumen":
//                                temperatura maxima y minima de hoy, lluvia del mes y del año
//   /?id=IZARAGOZ123          -> datos de cualquier estacion de Weather Underground
//   /cerca?lat=42.04&lon=-0.58 -> estaciones cercanas (JSON)
//   /cerca?lat=..&lon=..&formato=texto -> lo mismo en texto sencillo: ID;Nombre;km por linea
//
// La clave de la API NO va en el codigo: se guarda como variable secreta WU_KEY
// (Workers > tu worker > Settings > Variables and Secrets > Add > Secret).
// Cada respuesta se guarda 90 s en la cache de Cloudflare para no gastar consultas.
//
// Lluvia del mes y del año: se suman los totales diarios del historial de la estacion.
// Los meses ya cerrados no cambian, asi que se guardan para no volver a pedirlos:
//   - en memoria (siempre, pero se pierde cuando Cloudflare reinicia el worker)
//   - y en KV si existe el enlace DATOS (recomendado, ver README: dura para siempre).
// La primera vez del año hay que leer muchos dias; se hace poco a poco (max. 20
// consultas cada vez) y mientras tanto la radio muestra "calculando".

const ESTACION_POR_DEFECTO = "IALMUDVA4";
const CACHE_SEGUNDOS = 90;
const MAX_DIAS_POR_PETICION = 20;   // la API deja 30 consultas por minuto
const memoria = new Map();          // cache en memoria del worker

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
  const datos = await r.json();

  // el resumen es un extra: si falla, se mandan los datos actuales igualmente
  try {
    datos.resumen = await resumen(id, datos, env);
  } catch (e) {
    datos.resumen = { error: e.message };
  }
  return json(JSON.stringify(datos));
}

/* ---------- resumen: max/min de hoy, lluvia del mes y del año ---------- */

async function resumen(id, actual, env) {
  const obs = (actual.observations || [])[0] || {};
  // fecha local de la estacion, sacada de su propia hora: "2026-12-10 15:40:50"
  const hoy = (obs.obsTimeLocal || "").slice(0, 10).replace(/-/g, "");
  if (!/^\d{8}$/.test(hoy)) return {};
  const lluviaHoy = num((obs.metric || {}).precipTotal);
  const res = {};

  // temperatura maxima y minima de hoy (observaciones de cada 5 minutos)
  const mm = await guardado(`maxmin:${id}:${hoy}`, 300, async () => {
    const api = "https://api.weather.com/v2/pws/observations/all/1day" +
      `?stationId=${id}&format=json&units=m&numericPrecision=decimal&apiKey=${env.WU_KEY}`;
    const r = await fetch(api);
    if (!r.ok) return null;
    let max = null, min = null;
    for (const o of (await r.json()).observations || []) {
      if (!(o.obsTimeLocal || "").replace(/-/g, "").startsWith(hoy)) continue;
      const m = o.metric || {};
      const alta = m.tempHigh ?? m.tempAvg, baja = m.tempLow ?? m.tempAvg;
      if (typeof alta === "number" && (max === null || alta > max)) max = alta;
      if (typeof baja === "number" && (min === null || baja < min)) min = baja;
    }
    return max === null ? null : { max, min };
  });
  if (mm) {
    res.maxHoy = Math.max(mm.max, num((obs.metric || {}).temp, mm.max));
    res.minHoy = Math.min(mm.min, num((obs.metric || {}).temp, mm.min));
  }

  // lluvia: cada mes del año hasta ayer + lo de hoy (empezando por el mes actual,
  // para que la lluvia del mes salga cuanto antes)
  const ano = hoy.slice(0, 4), mesActual = +hoy.slice(4, 6), diaHoy = +hoy.slice(6, 8);
  const presupuesto = { dias: MAX_DIAS_POR_PETICION };
  let total = 0, completo = true, lluviaMes = null;
  for (let mes = mesActual; mes >= 1; mes--) {
    const hasta = mes < mesActual ? diasDelMes(+ano, mes) : diaHoy - 1;   // ultimo dia a sumar
    const t = await lluviaDelMes(id, +ano, mes, hasta, presupuesto, env);
    if (t === null) completo = false; else total += t;
    if (mes === mesActual) lluviaMes = t;
  }
  if (lluviaMes !== null) res.lluviaMes = redondea(lluviaMes + lluviaHoy);
  if (completo) res.lluviaAno = redondea(total + lluviaHoy);
  else res.calculando = 1;
  return res;
}

// suma la lluvia del mes desde el dia 1 hasta el dia "hasta" (incluido); null si aun no esta completa
async function lluviaDelMes(id, ano, mes, hasta, presupuesto, env) {
  if (hasta < 1) return 0;
  const clave = `lluvia:${id}:${ano}${dos(mes)}`;
  let e = await leer(clave, env) || { total: 0, hasta: 0 };
  if (e.hasta > hasta) e = { total: 0, hasta: 0 };   // no deberia pasar; por si acaso se recalcula
  if (e.hasta === hasta) return e.total;

  const desde = e.hasta + 1;
  // 1) intento rapido: el rango entero en una sola consulta
  if (presupuesto.dias > 0 && !e.sinRango) {
    presupuesto.dias--;
    const obs = await historial(id, `&startDate=${ano}${dos(mes)}${dos(desde)}&endDate=${ano}${dos(mes)}${dos(hasta)}`, env);
    if (obs) {
      const dias = new Set(obs.map(o => (o.obsTimeLocal || "").slice(0, 10)));
      if (dias.size >= hasta - desde + 1 || obs.length >= hasta - desde + 1) {
        e = { total: e.total + obs.reduce((a, o) => a + num((o.metric || {}).precipTotal), 0), hasta };
        await guardar(clave, e, env);
        return e.total;
      }
    }
    e.sinRango = true;   // la API no acepta rangos: dia a dia
  }
  // 2) dia a dia, poco a poco (cada dia que falta es una consulta)
  while (e.hasta < hasta && presupuesto.dias > 0) {
    presupuesto.dias--;
    const dia = e.hasta + 1;
    const obs = await historial(id, `&date=${ano}${dos(mes)}${dos(dia)}`, env);
    if (obs === null) break;   // error de la API: se sigue en la proxima peticion
    e.total += obs.reduce((a, o) => a + num((o.metric || {}).precipTotal), 0);
    e.hasta = dia;
  }
  await guardar(clave, e, env);
  return e.hasta === hasta ? e.total : null;
}

async function historial(id, fechas, env) {
  const api = "https://api.weather.com/v2/pws/history/daily" +
    `?stationId=${id}&format=json&units=m&numericPrecision=decimal${fechas}&apiKey=${env.WU_KEY}`;
  const r = await fetch(api);
  if (r.status === 204) return [];          // ese dia la estacion no mando datos
  if (!r.ok) return null;
  return (await r.json()).observations || [];
}

/* ---------- almacen: memoria + KV (si esta enlazado como DATOS) ---------- */

async function leer(clave, env) {
  if (memoria.has(clave)) return memoria.get(clave).v;
  if (env.DATOS) {
    const v = await env.DATOS.get(clave, "json");
    if (v) memoria.set(clave, { v, hasta: Infinity });
    return v;
  }
  return null;
}

async function guardar(clave, v, env) {
  memoria.set(clave, { v, hasta: Infinity });
  if (env.DATOS) await env.DATOS.put(clave, JSON.stringify(v));
}

// valor que caduca a los "segundos" (solo en memoria)
async function guardado(clave, segundos, calcula) {
  const m = memoria.get(clave);
  if (m && m.hasta > Date.now()) return m.v;
  const v = await calcula();
  if (v !== null) memoria.set(clave, { v, hasta: Date.now() + segundos * 1000 });
  return v;
}

function num(v, defecto = 0) { return typeof v === "number" && isFinite(v) ? v : defecto; }
function dos(n) { return String(n).padStart(2, "0"); }
function diasDelMes(ano, mes) { return new Date(Date.UTC(ano, mes, 0)).getUTCDate(); }
function redondea(v) { return Math.round(v * 10) / 10; }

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
