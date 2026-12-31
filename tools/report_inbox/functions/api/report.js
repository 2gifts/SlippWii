// The inbox SlippWii sends problem reports to (docs/REPORTS.md): a Cloudflare Pages Function.
//
//   POST /api/report    the body reports.c (the loader) makes; 200 "stored"
//
// SlippWii is open source, so nothing in it can prove a request is SlippWii's: anyone can send here. What
// keeps that harmless: this only takes in. Nothing here reads a report back, lists or replaces one (the
// maintainer does, signed in to Cloudflare: tools/report_inbox/inbox.py). It takes plain ASCII in the shape
// of a report, at most MAX_BODY, so many a sender and in all a day, and each is gone after KEEP_DAYS.
//
// The sender's address is not kept: a keyed hash of it, with the day in it, counts the day's reports and
// goes after two days. The report does not have it.
//
// Bindings: REPORTS (KV), HASH_KEY (secret), DISCORD_WEBHOOK (secret, optional: a line a report).
// The KV key "off", any value, turns the inbox off (410): no SlippWii update needed.
// A SlippWii tries again at its next start after a 5xx, and not after any other answer.

export const MAX_BODY = 256 * 1024;
export const KEEP_DAYS = 60;
export const SENDER_DAY = 12;
export const ALL_DAY = 300;
export const ALL_DAY_BYTES = 15 * 1024 * 1024; // (60 days of it is under the free plan's 1 GB)
const DAY = 86400;

const HEAD = /^SLIPPWII-REPORT 1 ([2-9A-HJKMNP-TV-Z]{5}) (\d{1,2}\.\d{1,2}\.\d{1,2}(?:-[a-z0-9.]{1,16})?) (auto|asked)$/;
const FILE = /^=== ((?:crash|hang|freeze|desync|lost|dropped|never-started|connect|disc|log)-[1-8]\.txt|reports\.txt) (\d{1,6})$/;

const say = (status, text) =>
  new Response(text, { status, headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store" } });

// The body in parts, or null when it is not a report: the first line, then each file, "=== NAME BYTES\n" and
// its bytes, to the end.
export function parse(bytes) {
  for (const b of bytes) if (b !== 10 && b !== 13 && b !== 9 && (b < 32 || b > 126)) return null;
  const text = new TextDecoder().decode(bytes);
  let end = text.indexOf("\n");
  const head = end > 0 && end < 80 && HEAD.exec(text.slice(0, end));
  if (!head) return null;
  const files = [];
  for (let at = end + 1; at < text.length; ) {
    end = text.indexOf("\n", at);
    const f = end > 0 && end - at < 60 && FILE.exec(text.slice(at, end));
    if (!f || files.length >= 12) return null;
    const size = Number(f[2]);
    const body = text.slice(end + 1, end + 1 + size);
    if (body.length !== size || (f[1] !== "reports.txt" && !body.startsWith("SlippWii "))) return null;
    files.push({ name: f[1], text: body });
    at = end + 1 + size;
  }
  if (!files.length) return null;
  const verdict = /^VERDICT (.{1,160})/m.exec(files[0].text.slice(0, 600));
  return { code: head[1], version: head[2], how: head[3], files, verdict: verdict ? verdict[1].trim() : "" };
}

// The body, or null past MAX_BODY (whatever Content-Length says).
async function read(request) {
  const parts = [];
  let size = 0;
  if (!request.body) return new Uint8Array(0);
  const reader = request.body.getReader();
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    size += value.length;
    if (size > MAX_BODY) {
      await reader.cancel();
      return null;
    }
    parts.push(value);
  }
  const all = new Uint8Array(size);
  let at = 0;
  for (const p of parts) {
    all.set(p, at);
    at += p.length;
  }
  return all;
}

async function sender(ip, day, key) {
  if (ip.includes(":")) ip = ip.split(":").slice(0, 4).join(":"); // (a home's IPv6 network)
  const k = await crypto.subtle.importKey("raw", new TextEncoder().encode(key), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
  const mac = new Uint8Array(await crypto.subtle.sign("HMAC", k, new TextEncoder().encode(`${day} ${ip}`)));
  return [...mac.slice(0, 10)].map((b) => b.toString(16).padStart(2, "0")).join("");
}

export async function onRequestPost({ request, env, waitUntil }) {
  if (!env.HASH_KEY) return say(503, "off");
  if (Number(request.headers.get("Content-Length")) > MAX_BODY) return say(413, "too big");
  const now = new Date();
  const day = now.toISOString().slice(0, 10);
  const mine = `n/${day}/${await sender(request.headers.get("CF-Connecting-IP") || "", day, env.HASH_KEY)}`;
  const whole = `n/${day}/all`;
  const [off, sent, all] = await Promise.all([
    env.REPORTS.get("off"),
    env.REPORTS.get(mine),
    env.REPORTS.get(whole, "json"),
  ]);
  if (off !== null) return say(410, "off");
  if (Number(sent) >= SENDER_DAY) return say(429, "enough for today");
  const total = all || { n: 0, bytes: 0 };
  if (total.n >= ALL_DAY || total.bytes >= ALL_DAY_BYTES) return say(429, "enough for today");
  const bytes = await read(request);
  if (!bytes) return say(413, "too big");
  const report = parse(bytes);
  if (!report) return say(400, "not a report");

  const id = `${now.toISOString().replace(/[-:]/g, "").slice(0, 15)}-${report.code}-${crypto.randomUUID().slice(0, 6)}`;
  await env.REPORTS.put(`r/${id}`, bytes, {
    expirationTtl: KEEP_DAYS * DAY,
    metadata: { code: report.code, version: report.version, how: report.how, verdict: report.verdict, bytes: bytes.length },
  });
  // (KV counts late when many come at once: the limits are rough)
  await Promise.all([
    env.REPORTS.put(mine, String(Number(sent) + 1), { expirationTtl: 2 * DAY }),
    env.REPORTS.put(whole, JSON.stringify({ n: total.n + 1, bytes: total.bytes + bytes.length }), { expirationTtl: 2 * DAY }),
  ]);
  if (env.DISCORD_WEBHOOK) waitUntil(tell(env.DISCORD_WEBHOOK, report, id));
  return say(200, "stored");
}

export const onRequest = () => say(405, "POST only");

async function tell(webhook, r, id) {
  const clean = (s) => s.replace(/[`@<>\\]/g, "");
  try {
    await fetch(webhook, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        content: `**${r.code}** on ${clean(r.version)}${r.how === "asked" ? " (Send Logs Now)" : ""}: \`${clean(r.verdict || "no verdict")}\`\n-# ${id}`,
        allowed_mentions: { parse: [] },
      }),
    });
  } catch {}
}
