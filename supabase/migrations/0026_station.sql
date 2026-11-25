-- Reclaim — the station keeps the boxes' keys.
--
-- A box's card is its key: the secret in its code is what the first phone
-- to scan it makes the box's place from (`dock_place`, 0013/0025). Until now
-- the factory kept every key in a boxes.csv on whichever Mac made the card,
-- so two people making boxes meant two lists, and a lost card could only be
-- printed again on the Mac that made it.
--
-- Now the station (station/, a page in Chrome) keeps them here: one row per
-- box, made once. The server mints the secret, so a box can't be given two —
-- asking again for a box that has one answers with the one it has. Nothing
-- about a place changes: the server still learns of a box when its card is
-- first scanned, exactly as before.
--
-- No phone reads this. It lives in `ops`, which PostgREST doesn't serve, and
-- the three functions that touch it are granted to service_role alone — the
-- `station` Edge Function, which checks the station's passcode first.

create table ops.cards (
  box       text primary key check (box ~ '^[0-9A-F]{8}$'),
  -- The whole link as printed, so a reprint is the same card. Null for a box
  -- whose card was made before the station kept keys: it has one, and the
  -- station must not make it another.
  code      text unique check (code is null or code ~ '^https://[a-z0-9.-]+/p/[A-Za-z0-9_-]{43}\?b=[0-9A-F]{8}$'),
  made_at   timestamptz not null default now(),
  made_by   text not null default '' check (length(made_by) <= 60),
  firmware  text not null default '' check (length(firmware) <= 20),
  printed   integer not null default 0
);

revoke all on ops.cards from public, anon, authenticated;

-- ------------------------------------------------------- a box's card
-- The box's card: made now if it has none, and otherwise the one it has —
-- `fresh` says which. Each call is a printing, so `printed` counts them.

create or replace function app.station_card(
  p_box text, p_domain text, p_by text default '', p_firmware text default '')
returns table (code text, made_at timestamptz, made_by text, fresh boolean)
language plpgsql security definer set search_path = '' as $$
declare
  v_box    text := upper(p_box);
  v_secret text;
  v_fresh  boolean;
begin
  if v_box !~ '^[0-9A-F]{8}$' then
    raise exception 'not a box id: %', p_box using errcode = '22023';
  end if;
  if p_domain !~ '^[a-z0-9.-]+$' then
    raise exception 'not a domain: %', p_domain using errcode = '22023';
  end if;

  -- The same shape as the server's other codes (0025): 32 bytes, URL-safe.
  v_secret := translate(encode(extensions.gen_random_bytes(32), 'base64'), '+/=', '-_');

  insert into ops.cards as c (box, code, made_by, firmware)
  values (v_box, format('https://%s/p/%s?b=%s', p_domain, v_secret, v_box),
          left(coalesce(p_by, ''), 60), left(coalesce(p_firmware, ''), 20))
  on conflict (box) do nothing;
  v_fresh := found;

  return query
  update ops.cards c set printed = c.printed + 1
   where c.box = v_box and c.code is not null
  returning c.code, c.made_at, c.made_by, v_fresh;

  -- A box with a card made before the station: say so, and make nothing.
  if not found then
    return query select null::text, c.made_at, c.made_by, false
                   from ops.cards c where c.box = v_box;
  end if;
end $$;

-- ------------------------------------------------------- every box made
-- What the station lists: no codes, and whether each box's card has been
-- scanned yet — a place made from its secret.

create or replace function app.station_cards()
returns table (box text, made_at timestamptz, made_by text, firmware text,
               printed integer, has_key boolean, set_up boolean)
language sql stable security definer set search_path = '' as $$
  select c.box, c.made_at, c.made_by, c.firmware, c.printed, c.code is not null,
         c.code is not null and exists (
           select 1 from public.places p
            where p.join_secret_hash = encode(extensions.digest(
                    substring(c.code from '/p/([A-Za-z0-9_-]+)'), 'sha256'), 'hex'))
    from ops.cards c
   order by c.made_at desc
$$;

-- ------------------------------------------------------- the wrappers
-- PostgREST serves `public` only (0005). These are for the Edge Function's
-- service role and nobody else.

create or replace function public.station_card(
  p_box text, p_domain text, p_by text default '', p_firmware text default '')
returns table (code text, made_at timestamptz, made_by text, fresh boolean)
language sql volatile security invoker set search_path = '' as $$
  select * from app.station_card(p_box, p_domain, p_by, p_firmware)
$$;

create or replace function public.station_cards()
returns table (box text, made_at timestamptz, made_by text, firmware text,
               printed integer, has_key boolean, set_up boolean)
language sql stable security invoker set search_path = '' as $$
  select * from app.station_cards()
$$;

revoke all on function app.station_card(text, text, text, text) from public, anon, authenticated;
revoke all on function app.station_cards() from public, anon, authenticated;
revoke all on function public.station_card(text, text, text, text) from public, anon, authenticated;
revoke all on function public.station_cards() from public, anon, authenticated;

grant usage on schema app to service_role;
grant execute on function app.station_card(text, text, text, text) to service_role;
grant execute on function app.station_cards() to service_role;
grant execute on function public.station_card(text, text, text, text) to service_role;
grant execute on function public.station_cards() to service_role;
