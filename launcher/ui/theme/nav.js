/* The left menu and the home panel's buttons. main.js owns the screens; this only
 * connects the menu to them and keeps the chosen bar in step. */
(() => {
  const $ = (s) => document.querySelector(s);
  const pills = {
    accounts: $("#accounts-pill"),
    addons: $("#addons-pill"),
    settings: $("#settings-pill"),
    phone: $("#phone-pill"),
  };

  function current() {
    if ($("#sheet").hidden) return "accounts";
    for (const k of ["addons", "settings", "phone"]) {
      const c = $("#sheet-" + k);
      if (c && !c.hidden) return k;
    }
    return "";
  }
  // one gold chevron that glides to the chosen bar, on a spring
  const chev = document.createElement("i");
  chev.id = "nav-chev";
  $(".pills").append(chev);
  let first = true;
  function glide(p) {
    if (!p) return;
    const y = p.offsetTop + (p.offsetHeight - 12) / 2;
    if (first) chev.style.transition = "none";
    chev.style.transform = `translateY(${y}px)`;
    if (first) {
      void chev.offsetWidth;
      chev.style.transition = "";
      first = false;
    }
  }
  function sync() {
    const now = current();
    for (const [k, p] of Object.entries(pills)) p.classList.toggle("on", k === now);
    document.body.dataset.view = now;
    glide(pills[now]);
  }

  pills.accounts.addEventListener("click", () => {
    const done = document.querySelector(".sheet:not([hidden]) .done");
    if (done) done.click();
  });
  $("#add-pill").addEventListener("click", () => $("#first-account").click());
  // a click outside a dialog closes it
  document.addEventListener("mousedown", (e) => {
    const t = e.target;
    if (t.closest(".dd-list, #acct-menu")) return;
    const otp = $("#phase-otp");
    if (document.body.classList.contains("signin-open") && !t.closest("#phase-select")) return $("#select-cancel").click();
    if (!otp.hidden && !t.closest("#phase-otp")) return $("#otp-cancel").click();
    if (!$("#dlg-bug").hidden && !t.closest("#dlg-bug, #bug-pill") && !$("#dlg-bug").classList.contains("sending")) return $("#bug-cancel").click();
    if (!$("#dlg-exit").hidden && !t.closest("#dlg-exit")) return $("#exit-cancel").click();
    const sheet = $("#sheet");
    if (!sheet.hidden && t === sheet) {
      const card = sheet.querySelector(".card:not([hidden])");
      if (!card || card.matches("#sheet-settings, #sheet-addons, #sheet-phone")) return;
      (card.querySelector(".done") || card.querySelector("#wz-cancel"))?.click();
    }
  });
  const ask = $("#dlg-exit");
  $("#exit-pill").addEventListener("click", () => { ask.hidden = false; });
  $("#exit-cancel").addEventListener("click", () => { ask.hidden = true; });
  $("#exit-ok").addEventListener("click", () => $("#win-close").click());
  document.addEventListener("keydown", (e) => { if (e.key === "Escape") ask.hidden = true; });
  $("#acct-add").addEventListener("click", () => $("#first-account").click());

  $("#acct-edit-btn").addEventListener("click", () => $("#acct-edit").click());
  const form = $("#phase-select");
  $("#acct-signin").addEventListener("click", () => {
    if ($("#ask-passwords").hidden) form.requestSubmit();
    else document.body.classList.add("signin-open");
  });
  $("#select-cancel").addEventListener("click", () => document.body.classList.remove("signin-open"));
  form.addEventListener("submit", () => document.body.classList.remove("signin-open"));
  new MutationObserver(() => {
    if (form.hidden) document.body.classList.remove("signin-open");
  }).observe(form, { attributes: true, attributeFilter: ["hidden"] });

  const mo = new MutationObserver(sync);
  mo.observe($("#sheet"), { attributes: true, attributeFilter: ["hidden"] });
  for (const c of document.querySelectorAll("#sheet > .card")) mo.observe(c, { attributes: true, attributeFilter: ["hidden"] });
  sync();
})();
