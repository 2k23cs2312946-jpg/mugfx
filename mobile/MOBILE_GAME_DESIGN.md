# Mobile Game Design Notes (Reusable Playbook)

Design patterns, retention mechanics, playtest diagnostics, and monetization guardrails for mobile games built on `mugfx` + `mu_lib`.

---

## 1. Library vs Inline Game Code

Keep `mu_lib` / `mugfx/mobile` focused on code with real edge cases, wire formats, or ugly platform JNI. Write tiny game-tuned formulas inline in each game's `src/`.

**Already reusable in `mu_lib` / `mugfx/mobile`:**
- `mu_daily_seed.h` — deterministic UTC-day seed + modifier bitmask (`mu_daily_make`, `mu_daily_make_at`, `mu_daily_seconds_left`).
- `mu_retention.h` — skew-safe daily streak/calendar state (`mu_offline.h`-backed), forgiving pause vs reset, streak-freeze charges, rested bonus.
- `mu_telemetry.h` — consent-gated ring buffer of 48B flat events + OS-agnostic `mu_device_snap` + checksummed little-endian binary codec (revoking consent wipes the buffer).
- `android_app.h` / `app_device_info()` — coarse read-only battery `%`, charging flag, `BatteryManager` health/temp, `PowerManager` power-save + API>=29 thermal status, and RAM-based `perf_tier`.
- Existing companions: `mu_pcg.h`, `mu_offline.h`, `mu_econ.h`, `mu_loot.h` (alias table + pity), `mu_mod.h`, `mu_stats.h`, `mu_save.h`, `mu_director.h`, `mu_playermodel.h`, `mu_replay.h`, `mu_net.h`.

**Keep inline per game (don't prematurely generalize):**
- Coin/gem wallet checks (`if (coins < cost) return false; coins -= cost;`).
- One-shot tutorial flags (`uint32_t seen_mask`).
- Achievement/cosmetic unlock rules (plain function handles weird gameplay predicates cleanly).
- Local top-N score insert (~15 lines).
- Micro-quest text/triggers (only reuse `mu_daily_day_index` for UTC reset).
- Revive cost curve, near-miss bars, endowed progress, percentile medals, rage-quit threshold, and simple DDA/prompt streaks (reference snippets below).

**Worth adding to `mugfx/mobile/optional/` when a second game needs them:**
- Haptics helper (`VibrationEffect` API>=26 + legacy fallback).
- Text/clipboard share intent (`ACTION_SEND`) for daily result cards (file export requires `FileProvider` manifest setup).
- Async HTTPS GET/POST seam (kept out of `mu_lib`) for telemetry ingest & leaderboards.
- Play Billing seam (only once actually monetizing — lifecycle/acknowledge/restore is real boilerplate).

---

## 2. Opt-In Playtest Telemetry & Seed Analysis

- Gate collection behind an explicit toggle in Settings (e.g., *"Share anonymous playtest stats"*). Revoking clears buffered events (`mu_tel_set_consent(&log, 0)`).
- Log compact **event summaries** first — not full input streams:
  - `seed`, `session_id`, `unix_s`, `level_index` (platform/wave/stage), `value` (score/height), `duration_ms`, `kind`, `cause` (death/quit/report), `difficulty`, `input_mode`.
  - Attach `mu_device_snap` (`battery_pct`, `charging`, `low_power`, `battery_health`, `thermal_state`, `temp_deci_c`).
- Only attach a bounded input replay when a playtester explicitly taps **"Report seed (too easy / too hard)"**.
- Plot death heatmaps by `(level_index, setpiece/biome, difficulty, battery_bucket)` to catch unfair spikes vs skill issues.
- **Core retention metrics to derive:** sessions/day, runs/session, time-to-first-death, D1/D7/D30 return rate, and rage-quit rate (app exit within ~3–5s after death).

---

## 3. Battery, Charging, Thermal & Device Tier

- **Discharging + low battery + quit** separates *battery-forced exits* from *frustration quits* in playtest analysis.
- **Charging while playing** raises device temperature and extends sessions. Watch `thermal_state` (`MODERATE`/`SEVERE`/`CRITICAL`) and gently lower FX density or frame-rate cap before throttling causes stutter.
- Don't nag players with "phone health" alerts or claim hardware-diagnostic accuracy — keep signals coarse and aggregate.
- Use `perf_tier` (derived from coarse RAM/GPU capabilities) **only** for default graphics/thermal settings and aggregate crash/retention analytics — never personalized pricing.

---

## 4. Daily Challenges ("LeetCode-Style") & Leaderboards

- Reseed procedural generation per `(run_seed, chunk_or_platform_index)` so every device gets the exact same layout regardless of screen size, FX draws, or rescues.
- Drive `run_seed` and a daily modifier bitmask (`ALL_MOVING`, `GHOST_BLINK`, `TINY_PADS`, `NO_SPRINGS`, `CRUMBLE_ONLY`, etc.) from `mu_daily_make_at(game_salt, utc_now_s, rule_count, max_rules)`.
- Pair daily runs with:
  - Countdown to next UTC midnight (`mu_daily_seconds_left`).
  - Shareable text result card (`"Day #42 — 1,240m"`).
  - Tiered percentile medals/rewards (Bronze / Silver / Gold / Platinum) so casual players still earn something.
- **Competitive fairness:** disable revives, paid boosts, and hidden DDA in Daily Leaderboard and multiplayer race modes.
- Anti-cheat basics for a future HTTPS backend: validate plausible score vs `duration_ms` bounds and pair submissions with a rolling digest over `(game_id, day_index, seed, checkpoints, score)`.

---

## 5. Psychological Design & Retention Patterns (Ethical)

1. **Forgiving Daily Streaks:** Prefer a 7-day cycling calendar where missing a day *pauses* progress (`reset_on_miss = 0`) instead of wiping to day 1 — reduces churn after a broken streak. Offer earnable **Streak Freeze** charges.
2. **Near-Miss & In-World Markers:** Draw subtle lines at Personal Best and the next medal threshold (`"12m from Silver!"` on game-over). Beats noisy popups.
3. **Zeigarnik / Endowed Progress:** Show 2–3 bite-sized rotating micro-quests with visible progress bars on the game-over card (e.g., `"2/3 Daily Runs"`). Starting onboarding bars slightly filled lifts completion.
4. **Peak-End Rule & Fast Retry:** Keep instant restart `<0.5s`. End runs on positive stats (PB delta, collectibles freed, `"Top 18% today"` instead of raw `#48,291`).
5. **Soft Loss Aversion:** Shield-rescue slow-mo/hitstop/haptics, calm 3–5s revive countdown with an obvious Skip button (never a hidden dark-pattern `X`).
6. **Variable Reward Schedule (Not Gambling):** Occasional surprise bonus encounters (golden comet/rare bird) paired with `mu_loot.h` pity counters so dry streaks never feel broken.
7. **Rested / Comeback Bonus:** Small boost after `>6h` away (`mu_retention_rested_bonus`) instead of punitive energy timers.
8. **Contextual Micro-Hints:** Show a 1-line tip once per new hazard after a matching death cause, then never repeat.

---

## 6. Adaptive Difficulty (Player Agency First)

- **Default to honest prompts** over hidden tuning:
  - After 3+ consecutive runs well below par -> *"Tough stretch — try Chill?"*
  - After 3+ consecutive runs well above par -> *"Crushing it — try Hard?"*
- If you add silent micro-DDA, make it **opt-in**, bounded (`~0.90x–1.10x`), slow-moving (EMA over recent runs), and **always bypassed (`1.0f`) in daily/ranked/race modes**. Hidden rigging destroys trust when noticed.

```c
/* Minimal inline DDA + prompt pattern (skip in ranked/daily modes) */
typedef struct { float ema, mul; int runs, low, high; } Dda;

static int dda_record(Dda *d, float perf_ratio, bool enabled, bool ranked) {
    if (ranked) return 0; /* 0=none, 1=suggest easier, 2=suggest harder */
    d->ema = (d->runs++ == 0) ? perf_ratio : d->ema + 0.25f * (perf_ratio - d->ema);
    if (perf_ratio < 0.55f)      { d->low++;  d->high = 0; }
    else if (perf_ratio > 1.65f) { d->high++; d->low  = 0; }
    else                         { d->low = d->high = 0; }
    if (enabled && d->runs >= 2) {
        if (d->ema < 0.85f)      d->mul -= 0.02f;
        else if (d->ema > 1.15f) d->mul += 0.02f;
        if (d->mul < 0.90f) d->mul = 0.90f;
        if (d->mul > 1.10f) d->mul = 1.10f;
    }
    if (d->runs >= 2 && d->low  >= 3) return 1;
    if (d->runs >= 2 && d->high >= 3) return 2;
    return 0;
}
```

---

## 7. Monetization, Revives & Pricing Guardrails

- **Currency split:** Soft currency (coins earned freely) for upgrades/cosmetics; rare hard currency (gems/stars) earned slowly via streaks, daily milestones, and achievements — plus optional IAP bundles (no loot boxes).
- **Revives:** Escalating cost (`1 -> 2 -> 4`), capped at 1–3 per run, **disabled in ranked/daily/race modes**.
- **Pre-run boosts:** Keep them fun/convenient (headstart, start shield, magnet), never required to progress.
- **Do NOT price by phone model ("expensive phones pay more").** Screenshot backlash and review-bombs destroy trust, and manipulative targeting risks store-policy scrutiny. Instead:
  1. Use regional **PPP pricing** (Google Play country tiers).
  2. Offer a **SKU price ladder** ($0.99 starter / $3.99 value / $9.99 collector) so high-spend players self-select.

---

## 8. Tiny Inline Reference Snippets (Formerly `mu_pacer.h`)

```c
/* Escalating revive cost; returns 0 when ranked or cap reached. */
static uint32_t revive_cost(uint32_t base, uint32_t used, uint32_t max_uses, bool ranked) {
    if (ranked || used >= max_uses) return 0u;
    return base << used; /* 1 -> 2 -> 4 ... (cap max_uses small!) */
}

/* Near-miss progress toward target (PB or next medal). */
static float near_miss(int64_t cur, int64_t target, int64_t *rem_out) {
    if (target <= 0 || cur >= target) { if (rem_out) *rem_out = 0; return 1.0f; }
    if (rem_out) *rem_out = target - cur;
    return (cur <= 0) ? 0.0f : (float)cur / (float)target;
}

/* Endowed-progress visual lift (maps [0,1] -> [floor,1]). */
static float endowed_progress(float p, float floor_boost) {
    return floor_boost + (1.0f - floor_boost) * (p < 0.f ? 0.f : (p > 1.f ? 1.f : p));
}

/* Rage-quit check: player exits within threshold_ms of death. */
static bool is_rage_quit(uint32_t ms_since_death, uint32_t threshold_ms) {
    return ms_since_death <= threshold_ms;
}

/* Percentile medal tiers (lower top_pct is better; tune per game). */
static int medal_from_top_pct(float top_pct) {
    if (top_pct <= 0.0f)  return 0; /* none */
    if (top_pct <= 1.0f)  return 4; /* platinum */
    if (top_pct <= 10.0f) return 3; /* gold */
    if (top_pct <= 30.0f) return 2; /* silver */
    if (top_pct <= 60.0f) return 1; /* bronze */
    return 0;
}
```
