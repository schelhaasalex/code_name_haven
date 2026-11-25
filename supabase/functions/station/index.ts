// The station's door to the boxes' keys (migration 0026).
//
// The station page (station/) is public — it holds nothing but firmware
// anyone could build and a card template — and this is what it can't do
// without the passcode: make a box's card, print one again, list the boxes.
// The keys themselves never leave here except as the card being printed.
//
// Deployed with JWT verification off: the station has no account, and the
// passcode is the whole of its credential. A wrong one is answered slowly.
//
// Secrets, set in the dashboard (Edge Functions → Secrets), never in git:
//   STATION_PASSCODE   what the station's people type in
// SUPABASE_URL and SUPABASE_SERVICE_ROLE_KEY Supabase provides itself.
//
// POST { passcode, action: "cards" }
//   → { cards: [{ box, made_at, made_by, firmware, printed, has_key, set_up }] }
// POST { passcode, action: "card", box, domain, by, firmware }
//   → { code, made_at, made_by, fresh }   code null: a card made before the station

import { createClient } from "npm:@supabase/supabase-js@2.45.4";

const cors = {
  "access-control-allow-origin": "*",
  "access-control-allow-methods": "POST, OPTIONS",
  "access-control-allow-headers": "content-type",
};

const json = (status: number, body: unknown) =>
  new Response(JSON.stringify(body), { status, headers: { ...cors, "content-type": "application/json" } });

const env = (name: string) => {
  const value = Deno.env.get(name);
  if (!value) throw new Error(`${name} is not set`);
  return value;
};

// Equal in the time it takes, whatever the guess.
async function same(a: string, b: string): Promise<boolean> {
  const digest = async (s: string) =>
    new Uint8Array(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(s)));
  const [x, y] = await Promise.all([digest(a), digest(b)]);
  let diff = 0;
  for (let i = 0; i < x.length; i++) diff |= x[i] ^ y[i];
  return diff === 0;
}

Deno.serve(async (req) => {
  if (req.method === "OPTIONS") return new Response(null, { status: 204, headers: cors });
  if (req.method !== "POST") return json(405, { error: "POST only" });

  let body: { passcode?: string; action?: string; box?: string; domain?: string; by?: string; firmware?: string };
  try { body = await req.json(); } catch { return json(400, { error: "not JSON" }); }

  if (!(await same(body.passcode ?? "", env("STATION_PASSCODE")))) {
    await new Promise((r) => setTimeout(r, 1500));
    return json(401, { error: "That passcode isn't right." });
  }

  const admin = createClient(env("SUPABASE_URL"), env("SUPABASE_SERVICE_ROLE_KEY"));

  if (body.action === "cards") {
    const { data, error } = await admin.rpc("station_cards");
    if (error) return json(500, { error: error.message });
    return json(200, { cards: data ?? [] });
  }

  if (body.action === "card") {
    const { data, error } = await admin.rpc("station_card", {
      p_box: body.box ?? "", p_domain: body.domain ?? "",
      p_by: body.by ?? "", p_firmware: body.firmware ?? "",
    });
    if (error) return json(error.code === "22023" ? 400 : 500, { error: error.message });
    const row = Array.isArray(data) ? data[0] : data;
    if (!row) return json(500, { error: "no card came back" });
    return json(200, row);
  }

  // Passcode only: the page checks it before anything else is done.
  if (body.action === "hello") return json(200, { ok: true });

  return json(400, { error: "unknown action" });
});
