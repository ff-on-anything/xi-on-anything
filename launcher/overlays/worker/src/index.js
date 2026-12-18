// The launcher's overlay packs, from a private R2 bucket.
//
//   GET /v1/packs                 the catalog (index.json)
//   GET /v1/packs/<id>            a pack's manifest (packs/<id>/manifest.json)
//   GET /v1/packs/<id>/f/<path>   one file of a pack, with Range support
//
// Each request carries an app token in X-XIOA-Token. The token only keeps
// out casual use: anyone who takes it from the app can use it until it is
// dropped from APP_TOKENS.

const json = (body, status = 200) =>
  new Response(JSON.stringify(body), {
    status,
    headers: { "content-type": "application/json", "cache-control": "no-store" },
  });

function tokenOk(request, env) {
  const got = request.headers.get("x-xioa-token") || "";
  const tokens = (env.APP_TOKENS || "").split(",").map((t) => t.trim()).filter(Boolean);
  return got !== "" && tokens.includes(got);
}

// A pack id or file path from the URL, refused if it could leave its pack.
function clean(part) {
  const p = decodeURIComponent(part);
  if (!p || p.startsWith("/") || p.includes("\\") || p.split("/").some((s) => s === ".." || s === "")) return null;
  return p;
}

async function object(env, key, request) {
  const range = request.headers.get("range");
  const obj = await env.PACKS.get(key, range ? { range: request.headers } : {});
  if (!obj) return json({ error: "not found" }, 404);
  const headers = new Headers();
  obj.writeHttpMetadata(headers);
  headers.set("etag", obj.httpEtag);
  headers.set("accept-ranges", "bytes");
  if (range && obj.range) {
    const start = obj.range.offset ?? 0;
    const len = obj.range.length ?? obj.size - start;
    headers.set("content-range", `bytes ${start}-${start + len - 1}/${obj.size}`);
    headers.set("content-length", String(len));
    return new Response(obj.body, { status: 206, headers });
  }
  headers.set("content-length", String(obj.size));
  return new Response(obj.body, { headers });
}

export default {
  async fetch(request, env) {
    if (request.method !== "GET" && request.method !== "HEAD") return json({ error: "method" }, 405);
    if (!tokenOk(request, env)) return json({ error: "forbidden" }, 403);
    if (env.LIMIT) {
      const ip = request.headers.get("cf-connecting-ip") || "";
      const { success } = await env.LIMIT.limit({ key: ip });
      if (!success) return json({ error: "slow down" }, 429);
    }
    const path = new URL(request.url).pathname;
    if (path === "/v1/packs") return object(env, "index.json", request);
    const m = path.match(/^\/v1\/packs\/([^/]+)(?:\/f\/(.+))?$/);
    if (!m) return json({ error: "not found" }, 404);
    const id = clean(m[1]);
    if (!id) return json({ error: "bad pack" }, 400);
    if (!m[2]) return object(env, `packs/${id}/manifest.json`, request);
    const file = clean(m[2]);
    if (!file) return json({ error: "bad path" }, 400);
    return object(env, `packs/${id}/files/${file}`, request);
  },
};
