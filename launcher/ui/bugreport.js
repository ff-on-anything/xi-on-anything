// "Report a bug": a small form that uploads the launcher's and the game's logs and settings
// (bugreport.rs strips the secrets). The files are listed before anything is sent.
(() => {
  const { invoke } = window.__TAURI__.core;
  const { listen } = window.__TAURI__.event;
  const $ = (id) => document.getElementById(id);
  const dlg = $("dlg-bug");
  const what = $("bug-what");
  const line = $("bug-line");
  let sent = false;

  const kb = (n) => (n < 1024 ? `${n} B` : n < 1048576 ? `${(n / 1024).toFixed(1)} KB` : `${(n / 1048576).toFixed(1)} MB`);

  function say(text, kind = "") {
    line.textContent = text;
    line.className = "dlg-sub " + kind;
  }

  function busy(on) {
    dlg.classList.toggle("sending", on);
    $("bug-bar").hidden = !on;
    for (const el of dlg.querySelectorAll("textarea, input, #bug-send, #bug-cancel")) el.disabled = on;
  }

  async function listFiles() {
    const list = $("bug-list");
    list.innerHTML = "";
    try {
      const files = await invoke("bug_preview");
      for (const f of files) {
        const li = document.createElement("li");
        li.innerHTML = "<span></span><span></span>";
        li.firstChild.textContent = f.name;
        li.lastChild.textContent = kb(f.size);
        list.append(li);
      }
      const total = files.reduce((n, f) => n + f.size, 0);
      $("bug-files").parentElement.lastChild.textContent = ` Send these ${files.length} files (${kb(total)}), with passwords and tokens removed:`;
    } catch (e) {
      say(`Could not list the files: ${e}`, "bad");
    }
  }

  function open() {
    if (sent) {
      what.value = "";
      sent = false;
    }
    $("bug-cancel").hidden = false;
    $("bug-send").textContent = "Send";
    busy(false);
    say("");
    dlg.hidden = false;
    listFiles();
    what.focus({ preventScroll: true });
  }

  function close() {
    if (dlg.classList.contains("sending")) return;
    dlg.hidden = true;
  }

  async function send() {
    if (sent) return close();
    if (!what.value.trim()) {
      say("Say what happened first.", "bad");
      what.focus({ preventScroll: true });
      return;
    }
    say("Starting…");
    busy(true);
    try {
      const id = await invoke("bug_send", { what: what.value, contact: $("bug-contact").value, withFiles: $("bug-files").checked });
      sent = true;
      busy(false);
      $("bug-send").textContent = "Done";
      $("bug-cancel").hidden = true;
      say(`Sent. Thank you. Report ${id}.`, "ok");
      window.toast?.("Bug report sent.", { kind: "ok" });
    } catch (e) {
      busy(false);
      $("bug-send").textContent = "Try again";
      say(`Not sent. ${e}`, "bad");
    }
  }

  listen("bug-progress", (e) => {
    if (dlg.classList.contains("sending")) say(String(e.payload));
  });
  $("bug-pill").addEventListener("click", open);
  $("bug-cancel").addEventListener("click", close);
  dlg.addEventListener("submit", (e) => {
    e.preventDefault();
    send();
  });
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape" && !dlg.hidden) close();
  });
  window.openBugReport = open;
})();
