// The window with a controller (deck.rs sends its buttons as `pad` events): the d-pad or stick moves
// the focus to the nearest control that way, A presses it (a text field gets Steam's on-screen
// keyboard), B goes back (closes the browser, the sheet, the provider's panel), LB and RB step through
// the menu (the Settings sections inside Settings), X edits, Y adds (resets a setting in Settings),
// Start plays or signs in. Left and right also cross between the menu and the panel, and the prompt
// bar at the bottom shows the buttons of the pad in hand. The arrow keys move the same way when no text field has the
// focus. On a Steam Deck in Game Mode the window is the whole screen and folders are picked with
// the browser here (pickFolder), not the system's dialog.
(() => {
  const { invoke } = window.__TAURI__.core;
  const { listen } = window.__TAURI__.event;
  const html = document.documentElement;
  const FOCUSABLE = 'button, input, select, textarea, [tabindex]:not([tabindex="-1"])';
  let deck = false;

  invoke("platform_info").then((p) => {
    html.classList.add("os-" + p.os);
    deck = p.deck;
    if (deck) {
      html.classList.add("deck", "pad");
      html.dataset.pad = "deck";
    }
  });

  const shown = (el) => {
    if (el.disabled || el.closest("[hidden]")) return false;
    // a closed <details> keeps its contents laid out, out of sight
    const closed = el.closest("details:not([open])");
    if (closed && !el.closest("summary")) return false;
    if (el.checkVisibility && !el.checkVisibility({ checkVisibilityCSS: true })) return false;
    const r = el.getBoundingClientRect();
    if (r.width < 1 || r.height < 1) return false;
    const st = getComputedStyle(el);
    return st.visibility !== "hidden" && st.display !== "none" && st.pointerEvents !== "none";
  };
  // the layer on top: the folder browser, a sheet, else the whole window
  const open = (id) => {
    const e = document.getElementById(id);
    return e && !e.hidden && e.getClientRects().length ? e : null;
  };
  const layer = () => {
    const dd = document.querySelector(".dd-list");
    if (dd) return dd;
    const am = document.getElementById("acct-menu");
    if (am && !am.hidden) return am;
    const b = document.getElementById("browser");
    if (b && !b.hidden) return b;
    const d = open("dlg-bug") || open("dlg-exit") || open("phase-otp") || open("phase-busy") ||
      (document.body.classList.contains("signin-open") && open("phase-select"));
    if (d) return d;
    const sheet = document.getElementById("sheet");
    if (sheet && !sheet.hidden) return sheet;
    return document.body;
  };
  const targets = () => [...layer().querySelectorAll(FOCUSABLE)].filter((e) => shown(e) && !e.matches(".wz-dot"));
  const typing = (el) => el && (el.tagName === "TEXTAREA" || (el.tagName === "INPUT" && !["checkbox", "radio", "range", "button", "submit"].includes(el.type)));

  // the focus, marked with a class too: :focus does not match while the window is in the background
  let marked = null;
  function focus(el) {
    if (!el) return;
    if (marked) marked.classList.remove("pad-focus");
    (marked = el).classList.add("pad-focus");
    el.focus({ preventScroll: true });
    if (window.smoothScrollIntoView) window.smoothScrollIntoView(el);
    else el.scrollIntoView({ block: "nearest", inline: "nearest" });
    // the account list: the focused row is the selected one, so Sign in acts on what shows
    if (el.matches(".acct-row:not(.on)")) el.click();
  }

  // the nearest control the way dir goes: the gap to it that way, plus four times the gap across (none
  // when the two overlap across), so a wide field straight below beats a small box off to the side
  const inMenu = (el) => !!el && !!el.closest(".pills");
  const menuPill = () => document.querySelector(".pills .pill.on") || document.querySelector(".pills .pill");
  const panelStart = () => {
    const all = targets().filter((e) => !inMenu(e));
    return all.find((e) => e.matches(".acct-row.on")) || all[0];
  };
  // The menu stays in play on the window and on the Settings, Addons and Phone views. The setup dialog
  // and the pickers hold the focus alone.
  const modalSheet = () => ["sheet-wizard", "sheet-portrait", "sheet-wallpaper"].some((id) => !document.getElementById(id)?.hidden);
  const isBase = () => layer() === document.body || (layer() === document.getElementById("sheet") && !modalSheet());
  function move(dir) {
    const base = isBase();
    const all = targets();
    const cur = document.activeElement;
    if (!cur || cur === document.body || (!all.includes(cur) && !(base && inMenu(cur)))) {
      const play = document.getElementById("play");
      focus(all.includes(play) ? play : base ? panelStart() || menuPill() : all[0]);
      return;
    }
    // the menu and the panel are two zones: right enters the panel, left comes back
    if (base && inMenu(cur)) {
      if (dir === "right") return focus(panelStart() || cur);
      if (dir === "left") return;
      const ps = [...document.querySelectorAll(".pills .pill")].filter(shown);
      const next = ps[ps.indexOf(cur) + (dir === "down" ? 1 : -1)];
      if (next) focus(next);
      return;
    }
    if (!all.includes(cur)) return;
    const a = cur.getBoundingClientRect();
    const vertical = dir === "up" || dir === "down";
    let best = null, score = Infinity;
    for (const el of all) {
      if (el === cur) continue;
      const b = el.getBoundingClientRect();
      // that way: it starts past this one's middle (a wide field above is not "to the right")
      const midx = a.left + a.width / 2, midy = a.top + a.height / 2;
      const that = dir === "down" ? b.top > midy : dir === "up" ? b.bottom < midy : dir === "right" ? b.left > midx : b.right < midx;
      if (!that) continue;
      const along = Math.max(0, dir === "down" ? b.top - a.bottom : dir === "up" ? a.top - b.bottom : dir === "right" ? b.left - a.right : a.left - b.right);
      const across = vertical ? Math.max(0, b.left - a.right, a.left - b.right) : Math.max(0, b.top - a.bottom, a.top - b.bottom);
      const off = vertical ? Math.abs(b.left - a.left) : Math.abs(b.top - a.top);
      const s = along + 4 * across + 0.05 * off;
      if (s < score) (score = s), (best = el);
    }
    if (best) focus(best);
    else if (base && dir === "left") focus(menuPill());
  }

  // With a controller in use the focus never goes missing: when a screen change or a rebuilt list drops
  // it, it goes back to the last control, or the one the screen starts on.
  let lastFocus = null;
  function keepFocus() {
    if (!html.classList.contains("pad")) return;
    const cur = document.activeElement;
    // the usual case, quickly: the focus is on a control of the top layer
    if (cur && cur !== document.body && shown(cur)) {
      const ok = (layer().contains(cur) && cur.matches(FOCUSABLE) && !cur.matches(".wz-dot")) || (isBase() && inMenu(cur));
      if (ok) {
        lastFocus = cur;
        return;
      }
    }
    const all = targets();
    if (typing(cur) && shown(cur)) return;
    const base = isBase();
    const again = lastFocus && lastFocus.isConnected && all.includes(lastFocus) ? lastFocus : null;
    // a rebuilt row: the same account, again
    const same = !again && lastFocus && lastFocus.dataset && lastFocus.dataset.id
      ? all.find((e) => e.dataset && e.dataset.id === lastFocus.dataset.id && e.className === lastFocus.className.replace(" pad-focus", ""))
      : null;
    const play = document.getElementById("play");
    focus(again || same || (all.includes(play) ? play : base ? panelStart() || menuPill() : all[0]));
    lastFocus = document.activeElement;
  }
  setInterval(keepFocus, 150);
  // a dialog that opens takes the focus at once, then again once its steps have drawn
  const grab = () => {
    if (!html.classList.contains("pad")) return;
    lastFocus = null;
    keepFocus();
    setTimeout(keepFocus, 120);
    setTimeout(keepFocus, 450);
  };
  const sheetEl = document.getElementById("sheet");
  if (sheetEl) {
    new MutationObserver(grab).observe(sheetEl, { attributes: true, attributeFilter: ["hidden"], subtree: true });
  }
  // an open dialog holds the focus: it cannot sit on anything behind it
  document.addEventListener("focusin", (e) => {
    if (!html.classList.contains("pad") || isBase()) return;
    const top = layer();
    if (!top.contains(e.target)) keepFocus();
  });

  // a setting changes in place: left and right step its value
  function step(el, d) {
    if (el.tagName === "SELECT") {
      const i = Math.max(0, Math.min(el.options.length - 1, el.selectedIndex + d));
      if (i !== el.selectedIndex) {
        el.selectedIndex = i;
        el.dispatchEvent(new Event("change", { bubbles: true }));
      }
    } else if (el.type === "range" || el.type === "number") {
      d > 0 ? el.stepUp() : el.stepDown();
      el.dispatchEvent(new Event("input", { bubbles: true }));
      el.dispatchEvent(new Event("change", { bubbles: true }));
    } else if (el.type === "checkbox" && el.checked !== d > 0) {
      el.click();
    }
  }
  function lateral(dir) {
    const el = document.activeElement;
    if (el && el.closest && el.closest(".set-row") && el.matches(".dd, select, input[type=range], input[type=number], input[type=checkbox]")) {
      return step(el.matches(".dd") ? el.previousElementSibling : el, dir === "right" ? 1 : -1);
    }
    move(dir);
  }

  function press() {
    const el = document.activeElement;
    if (!el || el === document.body) return move("down");
    if (typing(el)) {
      el.focus();
      invoke("show_keyboard");
      return;
    }
    // A on a wizard choice picks it and moves the dialog on: to the field that still needs typing, else to
    // the next step
    if (el.matches(".wz-choice, .wz-game")) {
      // the step is found first: picking a game redraws the list and drops this row
      const step = el.closest(".wz-step");
      const next = document.getElementById("wz-next");
      el.click();
      setTimeout(() => {
        const fields = [...step.querySelectorAll(".wz-fields:not([hidden]) input, .wz-fields:not([hidden]) button")].filter(shown);
        const empty = fields.find((x) => x.matches("input") && !x.value);
        if (el.matches("[data-game=install]")) return focus(fields.find((x) => x.matches("button")) || next);
        if (el.matches("[data-game=locate]")) return focus(step.querySelector(".wz-game") || fields[0] || next);
        if (empty) return focus(empty);
        next.click();
      }, 60);
      return;
    }
    if (el.classList.contains("acct-row")) {
      el.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true }));
      return;
    }
    if (el.tagName === "SELECT") {
      // a step through its options: the system's list is awkward with a controller
      const n = el.options.length;
      if (n) {
        el.selectedIndex = (el.selectedIndex + 1) % n;
        el.dispatchEvent(new Event("change", { bubbles: true }));
      }
      return;
    }
    if (el.tagName === "INPUT" && (el.type === "checkbox" || el.type === "radio")) {
      el.click();
      return;
    }
    el.click();
  }

  function back() {
    if (document.querySelector(".dd-list")) {
      document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }));
      return;
    }
    const b = document.getElementById("browser");
    if (b && !b.hidden) return closeBrowser(null);
    if (open("dlg-bug")) return document.getElementById("bug-cancel").click();
    if (open("dlg-exit")) return document.getElementById("exit-cancel").click();
    const stop = document.getElementById("busy-cancel");
    if (open("phase-busy") && stop && !stop.hidden) return stop.click();
    if (document.body.classList.contains("signin-open")) return document.getElementById("select-cancel").click();
    const sheet = document.getElementById("sheet");
    if (sheet && !sheet.hidden) {
      document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }));
      requestAnimationFrame(() => focus(menuPill()));
      return;
    }
    if (typeof PROV !== "undefined" && PROV.hooks.padBack) return PROV.hooks.padBack();
    // home: the panel goes back to the menu, the menu to the exit question
    if (inMenu(document.activeElement)) return document.getElementById("exit-pill").click();
    focus(menuPill());
  }

  // LB / RB: the next menu item, or in Settings the next section
  function pills(step) {
    if (!isBase()) return;
    if (document.body.dataset.view === "settings" && document.getElementById("sheet-settings").dataset.level === "section") return window.settingsStep(step);
    if (document.body.dataset.view === "addons" && !inMenu(document.activeElement)) {
      const tabs = [...document.querySelectorAll("#sheet-addons [data-kind]")].filter((b) => !b.hidden);
      const on = Math.max(0, tabs.findIndex((b) => b.classList.contains("on")));
      tabs[(on + step + tabs.length) % tabs.length]?.click();
      return;
    }
    const order = ["accounts-pill", "addons-pill", "settings-pill"].map((i) => document.getElementById(i));
    const at = Math.max(0, order.findIndex((p) => p.classList.contains("on")));
    const next = order[(at + step + order.length) % order.length];
    next.click();
    focus(next);
  }

  function handle(button) {
    html.classList.add("pad");
    switch (button) {
      case "up": case "down": return move(button);
      case "left": case "right": return lateral(button);
      case "a": return press();
      case "b": return back();
      case "lb": return pills(-1);
      case "rb": return pills(1);
      case "x": {
        const cog = document.activeElement?.closest?.(".addon")?.querySelector(".addon-cog");
        if (document.body.dataset.view === "addons" && cog) return cog.click();
        const row = document.activeElement?.closest?.(".acct-row");
        if (document.body.dataset.view === "accounts" && layer() === document.body && row) row.querySelector(".acct-cog")?.click();
        return;
      }
      case "start": {
        if (open("dlg-bug")) return document.getElementById("bug-send").click();
        const wz = document.getElementById("sheet-wizard");
        if (wz && !wz.hidden && layer() === document.getElementById("sheet") && !document.body.classList.contains("signin-open")) return document.getElementById("wz-next").click();
        const form = document.getElementById("phase-select");
        if (document.body.classList.contains("signin-open") && layer() === form) return form.requestSubmit();
        const play = document.getElementById("play");
        if (layer() === document.body && play && shown(play)) play.click();
        return;
      }
      case "y": {
        if (typeof PROV !== "undefined" && PROV.hooks.padY) return PROV.hooks.padY();
        const row = document.activeElement?.closest?.(".set-row");
        if (row) return row.querySelector(".set-reset")?.click();
        const add = document.getElementById("add-pill");
        if (document.body.dataset.view === "accounts" && layer() === document.body && add) add.click();
        return;
      }
    }
  }

  /* --- the prompt bar: the buttons of the pad in hand ---------------------------------------------- */
  let kind = "xbox";
  const ring = (d, c) => `<svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true"><path d="${d}" stroke="${c}" fill="none" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/></svg>`;
  const disc = (inner, color, bg) => `<span class="gl" style="color:${color || "#fff"};background:${bg || "#1b1f26"}">${inner}</span>`;
  const cap = (t) => `<span class="gl cap">${t}</span>`;
  // roles are places on the pad: a south, b east, x west, y north
  const PS = {
    a: ring("M3.5 3.5l9 9M12.5 3.5l-9 9", "#7ea8ff"),
    b: '<svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true"><circle cx="8" cy="8" r="5" stroke="#ff6b6b" fill="none" stroke-width="2.4"/></svg>',
    x: ring("M3.5 3.5h9v9h-9z", "#f08cc8"),
    y: ring("M8 2.5l6 10.5H2z", "#5fd6a0"),
  };
  const XB = { a: ["A", "#6ec24a"], b: ["B", "#e5473a"], x: ["X", "#3b8fe5"], y: ["Y", "#f0c230"] };
  // the Switch names its buttons by place: A is the right one, B the bottom, X the top, Y the left
  const SWF = { a: "A", b: "B", x: "Y", y: "X" };
  const arrows = (d) => disc(`<svg width="14" height="14" viewBox="0 0 16 16" aria-hidden="true"><path d="${d}" fill="#fff"/></svg>`);
  function glyph(role) {
    if (XB[role]) {
      if (kind === "ps") return disc(PS[role]);
      if (kind === "switch") return disc(SWF[role], "#fff", "#2c3038");
      const [l, c] = XB[role];
      return disc(l, c);
    }
    const sh = { lb: { xbox: "LB", ps: "L1", switch: "L", deck: "L1" }, rb: { xbox: "RB", ps: "R1", switch: "R", deck: "R1" } };
    if (sh[role]) return cap(sh[role][kind]);
    if (role === "start") {
      return kind === "ps" ? cap("OPTIONS") : kind === "switch" ? disc(ring("M8 2.5v11M2.5 8h11", "#fff")) : disc(ring("M2.5 4.5h11M2.5 8h11M2.5 11.5h11", "#fff"));
    }
    if (role === "ud") return arrows("M8 2.5l3 3.5H5zM8 13.5l3-3.5H5z");
    if (role === "lr") return arrows("M2.5 8l3.5-3v6zM13.5 8l-3.5-3v6z");
    return "";
  }
  const sheetCard = () => [...document.querySelectorAll("#sheet > .card")].find((c) => !c.hidden && c.getClientRects().length);
  function context() {
    if (document.querySelector(".dd-list")) return "dialog";
    if (open("dlg-bug")) return open("dlg-bug").classList.contains("sending") ? "bugSending" : "bug";
    if (open("dlg-exit")) return "exit";
    if (open("phase-busy")) return document.getElementById("busy-cancel")?.hidden ? "busy-wait" : "busy";
    if (open("phase-otp")) return "dialog";
    if (document.body.classList.contains("signin-open")) return "signin";
    const card = !document.getElementById("sheet").hidden && sheetCard();
    if (card && (card.id === "sheet-portrait" || card.id === "sheet-wallpaper")) return "picker";
    if (card && card.id === "sheet-wizard") {
      const step = document.querySelector("#sheet-wizard .wz-step:not([hidden])")?.dataset.step;
      return "wizard-" + (step || "server");
    }
    const br = document.getElementById("browser");
    if (br && !br.hidden) return "dialog";
    if (inMenu(document.activeElement)) return "menu";
    const view = document.body.dataset.view || "accounts";
    if (view === "settings" && document.getElementById("sheet-settings").dataset.level === "list") return "settingsList";
    return view;
  }
  const SETS = {
    picker: [["ud lr", "Choose"], ["a", "Pick"], ["b", "Done"]],
    menu: [["ud", "Choose"], ["a", "Open"], ["lb rb", "Section"], ["b", "Exit"]],
    accounts: [["ud", "Choose"], ["a", "Sign in"], ["x", "Actions"], ["y", "Add"], ["lb rb", "Section"], ["b", "Menu"]],
    settings: [["ud", "Choose"], ["lr", "Change"], ["y", "Default"], ["lb rb", "Section"], ["b", "Menu"]],
    addons: [["ud", "Choose"], ["a", "On / off"], ["x", "Actions"], ["lb rb", "Ashita / Windower"], ["b", "Menu"]],
    phone: [["lb rb", "Section"], ["b", "Menu"]],
    settingsList: [["ud", "Choose"], ["a", "Open"], ["b", "Menu"]],
    "wizard-server": [["ud", "Choose"], ["a", "Select"], ["start", "Next"], ["b", "Cancel"]],
    "wizard-game": [["ud", "Choose"], ["a", "Select"], ["start", "Next"], ["b", "Back"]],
    "wizard-signin": [["ud", "Choose"], ["a", "Type or toggle"], ["start", "Next"], ["b", "Back"]],
    "wizard-mods": [["ud", "Choose"], ["a", "Select"], ["start", "Next"], ["b", "Back"]],
    "wizard-summary": [["ud", "Choose"], ["a", "Change"], ["start", "Add account"], ["b", "Back"]],
    busy: [["b", "Cancel"]],
    "busy-wait": [],
    bug: [["ud", "Choose"], ["a", "Select"], ["start", "Send"], ["b", "Cancel"]],
    bugSending: [],
    exit: [["a", "Exit"], ["b", "Cancel"]],
    dialog: [["ud", "Choose"], ["a", "Select"], ["b", "Cancel"]],
  };
  let painted = "";
  // The buttons on screen carry the pad button that presses them, as in the handheld designs.
  const BTN = {
    "exit-ok": "a", "bug-send": "start", "bug-cancel": "b", "wz-next": "start", play: "start",
    "busy-cancel": "b", "select-cancel": "b", "otp-cancel": "b", "exit-cancel": "b", "wz-cancel": "b", "wz-back": "b", "sign-out": "b",
  };
  function decorate() {
    for (const [id, role] of Object.entries(BTN)) {
      const el = document.getElementById(id);
      if (!el) continue;
      let g = el.querySelector(":scope > .btn-gl");
      if (!g) {
        g = document.createElement("span");
        g.className = "btn-gl";
        el.prepend(g);
      }
      g.innerHTML = `<span class="gs">${glyph(role)}</span>`;
    }
    // Cancel and Back can both show: only one of them gets the button
    const back = document.getElementById("wz-back");
    const cancel = document.getElementById("wz-cancel");
    if (cancel) cancel.querySelector(":scope > .btn-gl").hidden = !!(back && back.offsetParent);
  }
  function paint() {
    const bar = document.getElementById("prompts");
    if (!bar || !html.classList.contains("pad")) return;
    const ctx = context();
    const key = kind + "|" + ctx;
    if (key === painted) return;
    painted = key;
    decorate();
    const next = document.getElementById("wz-next")?.textContent.trim();
    bar.innerHTML = (SETS[ctx] || SETS.accounts)
      .map(([roles, label]) => [roles, ctx === "wizard-summary" && label === "Add account" && next ? next : label])
      .map(([roles, label]) => `<span class="pr"><span class="gs">${roles.split(" ").map(glyph).join("")}</span>${label}</span>`)
      .join("");
  }
  new MutationObserver(paint).observe(document.body, { attributes: true, attributeFilter: ["class", "data-view"] });
  document.addEventListener("focusin", paint);
  document.addEventListener("click", () => setTimeout(paint, 0));

  listen("pad", (e) => {
    // the game has the controller while the launcher is hidden
    if (document.hidden || !document.hasFocus()) return;
    drive(e.payload.button, e.payload.kind);
  });
  function drive(button, k) {
    if (k && k !== kind) (kind = k), (painted = ""), (html.dataset.pad = deck ? "deck" : k);
    // gilrs names buttons by place; the Switch's A is the right one, its East
    if (kind === "switch" && (button === "a" || button === "b")) button = button === "a" ? "b" : "a";
    handle(button);
    paint();
  }
  window.__padFake = drive;
  document.addEventListener("keydown", (e) => {
    if (typing(document.activeElement)) return;
    const dir = { ArrowUp: "up", ArrowDown: "down", ArrowLeft: "left", ArrowRight: "right" }[e.key];
    if (dir) {
      e.preventDefault();
      html.classList.add("pad");
      move(dir);
    }
  });
  // The Deck always has the console layout, even when the touch screen or a trackpad moves the pointer.
  document.addEventListener("mousemove", () => deck || html.classList.remove("pad"));

  /* --- the folder browser --------------------------------------------------------------------------- */
  let resolveBrowser = null;
  let found = null; // find_games' answer, once

  function closeBrowser(path) {
    const b = document.getElementById("browser");
    if (b) b.hidden = true;
    const r = resolveBrowser;
    resolveBrowser = null;
    if (r) r(path);
  }

  function row(label, cls, onClick) {
    const btn = document.createElement("button");
    btn.type = "button";
    btn.className = "browser-row " + (cls || "");
    btn.textContent = label;
    btn.addEventListener("click", onClick);
    return btn;
  }

  async function show(path) {
    const b = document.getElementById("browser");
    const list = b.querySelector(".browser-list");
    let at;
    try {
      at = await invoke("list_dirs", { path });
    } catch (err) {
      b.querySelector(".browser-path").textContent = String(err);
      return;
    }
    b.querySelector(".browser-path").textContent = at.path;
    b.querySelector(".browser-note").textContent = at.game ? "FINAL FANTASY XI is in this folder." : "";
    const use = b.querySelector(".browser-use");
    use.onclick = () => closeBrowser(at.path);
    list.innerHTML = "";
    if (path === "" && found && found.length) {
      const h = document.createElement("div");
      h.className = "browser-head";
      h.textContent = "Found";
      list.append(h);
      for (const g of found) list.append(row(g, "found", () => closeBrowser(g)));
      const h2 = document.createElement("div");
      h2.className = "browser-head";
      h2.textContent = at.path;
      list.append(h2);
    }
    if (at.parent) list.append(row("↑ Up", "up", () => show(at.parent)));
    for (const d of at.dirs) list.append(row(d, "", () => show(at.path.replace(/\/$/, "") + "/" + d)));
    focus(targets()[0]);
  }

  function ensureBrowser() {
    if (document.getElementById("browser")) return;
    const b = document.createElement("div");
    b.id = "browser";
    b.className = "browser glass";
    b.hidden = true;
    b.innerHTML =
      '<div class="browser-top"><span class="browser-title">Choose a folder</span><span class="browser-path mono dim small"></span></div>' +
      '<p class="browser-note dim small"></p><div class="browser-list"></div>' +
      '<div class="browser-foot"><button type="button" class="button browser-cancel">Cancel</button>' +
      '<button type="button" class="button strong browser-use">Use this folder</button></div>';
    document.body.append(b);
    b.querySelector(".browser-cancel").addEventListener("click", () => closeBrowser(null));
  }

  // A folder: the browser here on a Deck (or with a controller in hand), else the system's dialog.
  window.pickFolder = async function pickFolder() {
    if (!deck && !html.classList.contains("pad")) {
      return window.__TAURI__.dialog.open({ directory: true, multiple: false });
    }
    ensureBrowser();
    document.getElementById("browser").hidden = false;
    if (found == null) {
      document.querySelector("#browser .browser-note").textContent = "Looking for FINAL FANTASY XI…";
      found = await invoke("find_games").catch(() => []);
    }
    await show("");
    return new Promise((r) => (resolveBrowser = r));
  };
})();
