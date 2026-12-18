/* Smooth scrolling with velocity. A scroll glides to its target and slows into it, a held
 * direction on a controller builds speed, and a mouse wheel step carries on a little after the
 * click. Trackpads already scroll smoothly, so their small steps are left alone. */
(() => {
  const calm = matchMedia("(prefers-reduced-motion: reduce)");
  const runs = new WeakMap(); // scroller -> { to, v, raf }

  const scroller = (el) => {
    for (; el && el !== document.body; el = el.parentElement) {
      const o = getComputedStyle(el).overflowY;
      if ((o === "auto" || o === "scroll") && el.scrollHeight > el.clientHeight + 1) return el;
    }
    return null;
  };

  // A critically damped spring: no overshoot, and a long target is crossed faster than a short one.
  function glide(el, to) {
    to = Math.max(0, Math.min(el.scrollHeight - el.clientHeight, to));
    if (calm.matches) return void (el.scrollTop = to);
    let r = runs.get(el);
    if (!r) runs.set(el, (r = { v: 0, raf: 0, to }));
    r.to = to;
    if (r.raf) return;
    let last = performance.now();
    const tick = (now) => {
      const dt = Math.min(0.05, (now - last) / 1000);
      last = now;
      const k = 190, c = 2 * Math.sqrt(k); // stiffness, damping for critical
      const x = el.scrollTop;
      r.v += (k * (r.to - x) - c * r.v) * dt;
      el.scrollTop = x + r.v * dt;
      if (Math.abs(r.to - el.scrollTop) < 0.4 && Math.abs(r.v) < 8) {
        el.scrollTop = r.to;
        r.v = 0;
        r.raf = 0;
        return;
      }
      r.raf = requestAnimationFrame(tick);
    };
    r.raf = requestAnimationFrame(tick);
  }

  // an element brought into view with the least scroll, a margin kept above and below
  window.smoothScrollIntoView = (el, margin = 24) => {
    const sc = scroller(el);
    if (!sc) return;
    const a = el.getBoundingClientRect();
    const b = sc.getBoundingClientRect();
    const base = runs.get(sc)?.raf ? runs.get(sc).to : sc.scrollTop;
    // where the element will sit once a glide under way has landed
    const left = base - sc.scrollTop;
    const top = a.top - left;
    const bottom = a.bottom - left;
    if (top < b.top + margin) glide(sc, base - (b.top + margin - top));
    else if (bottom > b.bottom - margin) glide(sc, base + (bottom - (b.bottom - margin)));
  };

  document.addEventListener(
    "wheel",
    (e) => {
      if (e.ctrlKey || e.deltaX && Math.abs(e.deltaX) > Math.abs(e.deltaY)) return;
      const step = e.deltaMode === 1 ? e.deltaY * 40 : e.deltaMode === 2 ? e.deltaY * innerHeight : e.deltaY;
      if (Math.abs(step) < 40) return; // trackpad
      const sc = scroller(e.target);
      if (!sc) return;
      e.preventDefault();
      const r = runs.get(sc);
      glide(sc, (r && r.raf ? r.to : sc.scrollTop) + step * 1.4);
    },
    { passive: false },
  );
})();
