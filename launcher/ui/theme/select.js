/* Dropdowns drawn by the launcher, not the system. Each <select> stays in the page, hidden, as the
 * source of the value and the change event; a pill button shows it and opens a themed list. The list
 * takes the controller's focus while it is open (pad.js treats it as the top layer). */
(() => {
  const calm = matchMedia("(prefers-reduced-motion: reduce)");
  let list = null;
  let owner = null; // the pill that opened it

  const label = (sel) => sel.options[sel.selectedIndex]?.text ?? "";
  function sync(sel) {
    const b = sel.nextElementSibling;
    if (!b || !b.classList.contains("dd")) return;
    const v = b.querySelector(".dd-val");
    const t = label(sel);
    if (v.textContent !== t) v.textContent = t;
    b.disabled = sel.disabled;
    b.hidden = sel.hidden;
  }

  function enhance(sel) {
    if (sel.dataset.dd) return;
    sel.dataset.dd = "1";
    sel.classList.add("dd-native");
    const b = document.createElement("button");
    b.type = "button";
    b.className = "dd";
    b.innerHTML = '<span class="dd-val"></span><i class="dd-caret"></i>';
    if (sel.id) b.setAttribute("aria-label", sel.getAttribute("aria-label") || sel.id);
    sel.after(b);
    b.addEventListener("click", () => (list && owner === b ? close() : open(sel, b)));
    sel.addEventListener("change", () => sync(sel));
    new MutationObserver(() => sync(sel)).observe(sel, { childList: true, subtree: true, attributes: true });
    sync(sel);
  }

  function close(refocus = true) {
    if (!list) return;
    const b = owner;
    list.remove();
    list = owner = null;
    if (refocus && b && document.contains(b)) b.focus();
    b?.classList.remove("open");
  }

  // rows: [{ text, on, disabled, danger, confirm, run }]; confirm turns the first click into a question
  function show(b, rows, { right = false } = {}) {
    close(false);
    if (!b.offsetParent) return;
    owner = b;
    b.classList.add("open");
    list = document.createElement("div");
    list.className = "dd-list";
    list.setAttribute("role", "listbox");
    for (const row of rows) {
      const r = document.createElement("button");
      r.type = "button";
      r.className = "dd-opt" + (row.on ? " on" : "") + (row.danger ? " danger" : "");
      r.setAttribute("role", "option");
      r.disabled = !!row.disabled;
      r.textContent = row.text;
      r.addEventListener("click", () => {
        if (row.confirm && r.dataset.sure !== "1") {
          r.dataset.sure = "1";
          r.textContent = row.confirm;
          return;
        }
        close();
        row.run?.();
      });
      list.append(r);
    }
    document.body.append(list);
    // below the pill, or above it when there is no room
    const a = b.getBoundingClientRect();
    const room = innerHeight - a.bottom - 14;
    const above = room < 180 && a.top > room;
    const max = Math.max(140, Math.min(360, (above ? a.top : room) - 10));
    list.style.maxHeight = max + "px";
    list.style.minWidth = Math.max(a.width, right ? 170 : 0) + "px";
    const w = list.offsetWidth;
    const x = right ? a.right - w : a.left;
    list.style.left = Math.max(8, Math.min(innerWidth - w - 8, x)) + "px";
    list.style.top = above ? "auto" : a.bottom + 4 + "px";
    list.style.bottom = above ? innerHeight - a.top + 4 + "px" : "auto";
    if (calm.matches) list.style.animation = "none";
    const on = list.querySelector(".on") || list.querySelector(".dd-opt");
    on?.focus({ preventScroll: true });
    on?.scrollIntoView({ block: "center" });
  }

  function open(sel, b) {
    show(b, [...sel.options].map((o, i) => ({
      text: o.text,
      on: i === sel.selectedIndex,
      disabled: o.disabled,
      run: () => {
        if (sel.selectedIndex === i) return;
        sel.selectedIndex = i;
        sel.dispatchEvent(new Event("input", { bubbles: true }));
        sel.dispatchEvent(new Event("change", { bubbles: true }));
      },
    })));
  }

  // a themed action list under any button
  window.openMenu = (b, rows) => show(b, rows, { right: true });

  document.addEventListener("keydown", (e) => {
    if (!list) return;
    if (e.key === "Escape") {
      e.stopImmediatePropagation();
      e.preventDefault();
      close();
    } else if (e.key === "Tab") close(false);
  }, true);
  document.addEventListener("pointerdown", (e) => {
    if (list && !list.contains(e.target) && !owner.contains(e.target)) close(false);
  }, true);
  window.addEventListener("blur", () => close(false));
  window.addEventListener("resize", () => close(false));
  document.addEventListener("scroll", (e) => { if (list && !list.contains(e.target)) close(false); }, true);

  const scan = (root) => root.querySelectorAll?.("select").forEach(enhance);
  new MutationObserver((ms) => {
    for (const m of ms) for (const n of m.addedNodes) if (n.nodeType === 1) (n.tagName === "SELECT" ? enhance(n) : scan(n));
  }).observe(document.documentElement, { childList: true, subtree: true });
  scan(document);
  // a value set from code does not fire change
  setInterval(() => document.querySelectorAll("select.dd-native").forEach(sync), 300);
})();
