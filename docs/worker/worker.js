// worker.js - HAWK 370 release relay (Cloudflare Worker "hawk370-throttle-releases")
//
// Relays the binary files of GitHub Releases and adds the CORS header that
// GitHub's download CDN does not send (Access-Control-Allow-Origin), so the
// web installer (docs/index.html on GitHub Pages) may read the bytes.
//
// Route:
//   GET /<tag>/<filename>   ->  https://github.com/<OWNER>/<REPO>/releases/download/<tag>/<filename>
//
// Deploy: see README.md in this folder (wrangler deploy).

const OWNER = "bitsundbolts";
const REPO  = "hawk370-throttle";

// Only these installer pages may load the files through this worker
// (the GitHub Pages installer and the HAWK 370 website).
const ALLOWED_ORIGINS = [
  "https://bitsundbolts.github.io",
  "https://hawk370.bitsundbolts.com",
];

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    const origin = request.headers.get("Origin");

    if (request.method === "OPTIONS") {
      return new Response(null, { headers: corsHeaders(origin) });
    }
    if (request.method !== "GET" && request.method !== "HEAD") {
      return new Response("Method not allowed", { status: 405, headers: corsHeaders(origin) });
    }

    const [, rawTag, rawFile] = url.pathname.split("/");
    if (!rawTag || !rawFile) {
      return new Response("Usage: /<tag>/<filename>", { status: 400, headers: corsHeaders(origin) });
    }

    const tag  = decodeURIComponent(rawTag);
    const file = decodeURIComponent(rawFile);

    // Release files never change once published, so cache them at the edge:
    // repeat installs don't hit GitHub at all. The CORS header is set on every answer
    // (also from the cache), because it depends on the page that asks.
    const cacheKey = new Request(url.toString(), { method: "GET" });
    const cache = caches.default;
    const cached = await cache.match(cacheKey);
    if (cached) return withCors(cached, origin);

    const upstream = `https://github.com/${OWNER}/${REPO}/releases/download/${encodeURIComponent(tag)}/${encodeURIComponent(file)}`;
    const ghResponse = await fetch(upstream, { redirect: "follow" });

    if (!ghResponse.ok) {
      return new Response(`Upstream error: ${ghResponse.status}`, {
        status: ghResponse.status,
        headers: corsHeaders(origin),
      });
    }

    const headers = new Headers(ghResponse.headers);
    headers.delete("content-disposition");   // no "Save as" dialog
    headers.set("Cache-Control", "public, max-age=86400, immutable");

    const response = new Response(ghResponse.body, { status: 200, headers });
    ctx.waitUntil(cache.put(cacheKey, response.clone()));
    return withCors(response, origin);
  },
};

// The page that asks gets its own address back if it is on the list; any other page gets the
// first entry, which its browser refuses. A direct download (no Origin) still works.
function corsHeaders(origin) {
  return {
    "Access-Control-Allow-Origin": ALLOWED_ORIGINS.includes(origin) ? origin : ALLOWED_ORIGINS[0],
    "Access-Control-Allow-Methods": "GET, HEAD, OPTIONS",
    "Vary": "Origin",
  };
}

function withCors(response, origin) {
  const out = new Response(response.body, response);
  for (const [key, value] of Object.entries(corsHeaders(origin))) out.headers.set(key, value);
  return out;
}
