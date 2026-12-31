(() => {
  "use strict";

  const chapters = Array.from(document.querySelectorAll("section.chapter[id]"));
  const railLinks = Array.from(document.querySelectorAll(".rail-link[data-chapter]"));
  const mobileLinks = Array.from(document.querySelectorAll(".mobile-drawer-nav a[data-chapter]"));
  const elevEl = document.getElementById("rail-elev");
  const mobileChapterLabel = document.getElementById("mobile-chapter-label");
  const ridgeProg = document.getElementById("ridge-progress");
  const ridgeDot = document.getElementById("ridge-dot");

  const ridgeLen = ridgeProg ? ridgeProg.getTotalLength() : 0;
  if (ridgeProg && ridgeLen) {
    ridgeProg.style.strokeDasharray = String(ridgeLen);
    ridgeProg.style.strokeDashoffset = String(ridgeLen);
  }

  // ---- Altitude ScrollSpy ----
  let ticking = false;
  function updateAltitude() {
    ticking = false;
    const doc = document.documentElement;
    const maxScroll = Math.max(1, doc.scrollHeight - window.innerHeight);
    const p = Math.min(1, Math.max(0, window.scrollY / maxScroll));

    if (elevEl) {
      elevEl.textContent = Math.round(p * 3600) + "m";
    }
    if (ridgeProg && ridgeLen) {
      ridgeProg.style.strokeDashoffset = String(ridgeLen * (1 - p));
      if (ridgeDot) {
        const pt = ridgeProg.getPointAtLength(ridgeLen * p);
        ridgeDot.setAttribute("cx", pt.x.toFixed(2));
        ridgeDot.setAttribute("cy", pt.y.toFixed(2));
      }
    }

    const probe = window.scrollY + window.innerHeight * 0.28;
    let active = chapters[0];
    for (const ch of chapters) {
      if (ch.offsetTop <= probe) active = ch;
    }
    if (active) {
      const id = active.id;
      for (const a of railLinks) {
        a.classList.toggle("active", a.dataset.chapter === id);
      }
      for (const a of mobileLinks) {
        a.classList.toggle("active", a.dataset.chapter === id);
      }
      if (mobileChapterLabel) {
        const title = active.dataset.label || id;
        mobileChapterLabel.textContent = title;
      }
    }
  }

  window.addEventListener("scroll", () => {
    if (!ticking) {
      ticking = true;
      requestAnimationFrame(updateAltitude);
    }
  }, { passive: true });
  window.addEventListener("resize", updateAltitude, { passive: true });
  updateAltitude();

  // ---- Dialect Switcher (standard / goat) ----
  const dialectBtns = Array.from(document.querySelectorAll("[data-dialect-btn]"));
  const dialectSwaps = Array.from(document.querySelectorAll(".dialect-swap[data-std][data-goat]"));
  let currentDialect = localStorage.getItem("mg_dialect") === "goat" ? "goat" : "standard";

  function applyDialect(mode) {
    currentDialect = mode === "goat" ? "goat" : "standard";
    localStorage.setItem("mg_dialect", currentDialect);
    for (const el of dialectSwaps) {
      el.textContent = currentDialect === "goat" ? el.dataset.goat : el.dataset.std;
    }
    for (const btn of dialectBtns) {
      const isMatch = btn.dataset.dialectBtn === currentDialect;
      btn.classList.toggle("active", isMatch);
      btn.setAttribute("aria-pressed", String(isMatch));
    }
    const mobileToggle = document.getElementById("mobile-dialect-btn");
    if (mobileToggle) {
      mobileToggle.textContent = currentDialect;
    }
  }

  for (const btn of dialectBtns) {
    btn.addEventListener("click", () => applyDialect(btn.dataset.dialectBtn));
  }
  const mobileDialectBtn = document.getElementById("mobile-dialect-btn");
  if (mobileDialectBtn) {
    mobileDialectBtn.addEventListener("click", () => {
      applyDialect(currentDialect === "standard" ? "goat" : "standard");
    });
  }
  applyDialect(currentDialect);

  // ---- Built-ins Category Filter ----
  const filterBtns = Array.from(document.querySelectorAll("[data-builtin-cat]"));
  const builtinRows = Array.from(document.querySelectorAll("#builtins-table tbody tr[data-cat]"));

  for (const btn of filterBtns) {
    btn.addEventListener("click", () => {
      const cat = btn.dataset.builtinCat;
      for (const b of filterBtns) {
        const active = b === btn;
        b.classList.toggle("active", active);
        b.setAttribute("aria-pressed", String(active));
      }
      for (const row of builtinRows) {
        const show = cat === "all" || row.dataset.cat === cat;
        row.classList.toggle("hidden-row", !show);
      }
    });
  }

  // ---- Live Base Playground (2..36 with BigInt) ----
  const baseValInput = document.getElementById("base-val");
  const baseFromInput = document.getElementById("base-from");
  const baseToInput = document.getElementById("base-to");
  const baseOutput = document.getElementById("base-output");

  const DIGITS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";

  function parseBigIntBase(str, base) {
    const clean = str.trim().toUpperCase();
    if (!clean) throw new Error("empty input");
    let neg = false;
    let i = 0;
    if (clean[0] === "-") {
      neg = true;
      i = 1;
    }
    if (i >= clean.length) throw new Error("missing digits");
    let acc = 0n;
    const b = BigInt(base);
    for (; i < clean.length; i++) {
      const idx = DIGITS.indexOf(clean[i]);
      if (idx < 0 || idx >= base) {
        throw new Error(`digit '${clean[i]}' invalid in base ${base}`);
      }
      acc = acc * b + BigInt(idx);
    }
    return neg ? -acc : acc;
  }

  function toBigIntBase(n, base) {
    if (n === 0n) return "0";
    const neg = n < 0n;
    let v = neg ? -n : n;
    const b = BigInt(base);
    let out = "";
    while (v > 0n) {
      out = DIGITS[Number(v % b)] + out;
      v = v / b;
    }
    return neg ? "-" + out : out;
  }

  function updateBaseLab() {
    if (!baseValInput || !baseFromInput || !baseToInput || !baseOutput) return;
    const raw = baseValInput.value.trim();
    const fb = parseInt(baseFromInput.value, 10);
    const tb = parseInt(baseToInput.value, 10);

    if (Number.isNaN(fb) || fb < 2 || fb > 36 || Number.isNaN(tb) || tb < 2 || tb > 36) {
      baseOutput.innerHTML = `<span class="err">slipped: base must be between 2 and 36</span>`;
      return;
    }

    try {
      const dec = parseBigIntBase(raw, fb);
      const conv = toBigIntBase(dec, tb);
      const safeRaw = raw.replace(/"/g, '\\"');
      baseOutput.innerHTML =
        `from_base("${safeRaw}", ${fb})        -> <span class="val">${dec.toString()}</span>\n` +
        `to_base(${dec.toString()}, ${tb})              -> <span class="val">"${conv}"</span>\n` +
        `convert_base("${safeRaw}", ${fb}, ${tb}) -> <span class="val">"${conv}"</span>`;
    } catch (err) {
      baseOutput.innerHTML = `<span class="err">slipped: ${err.message}</span>`;
    }
  }

  if (baseValInput) {
    baseValInput.addEventListener("input", updateBaseLab);
    baseFromInput.addEventListener("input", updateBaseLab);
    baseToInput.addEventListener("input", updateBaseLab);
    updateBaseLab();
  }

  // ---- Full-Stack Bridge Specimen ----
  const bridgeTabs = Array.from(document.querySelectorAll("[data-bridge-tab]"));
  const bridgeOut = document.getElementById("bridge-output");
  const bridgeViews = {
    c99: `<span class="cm">// generated by mg -&gt; gcc -O2</span>
<span class="kw">static</span> <span class="ty">Note</span> mg_peak_save(<span class="kw">const char</span> *body) {
  <span class="kw">return</span> (Note){ .id = <span class="num">1</span>, .body = body };
}

<span class="kw">void</span> mg_handle_req(mg_sock s, <span class="kw">const char</span> *req) {
  <span class="kw">if</span> (strncmp(req, <span class="str">"POST /_mg/save "</span>, <span class="num">15</span>) == <span class="num">0</span>) {
    <span class="kw">const char</span> *body = mg_json_str(json, <span class="str">"body"</span>);
    <span class="ty">Note</span> res = mg_peak_save(body);
    mg_send_json(s, note_to_json(res));
  }
}`,
    js: `<span class="cm">// embedded in GET / for valley page()</span>
<span class="kw">async function</span> <span class="fn">save</span>(body) {
  <span class="kw">const</span> r = <span class="kw">await</span> fetch(<span class="str">"/_mg/save"</span>, {
    method: <span class="str">"POST"</span>,
    headers: { <span class="str">"Content-Type"</span>: <span class="str">"application/json"</span> },
    body: JSON.stringify({ body })
  });
  <span class="kw">return await</span> r.json();
}

<span class="kw">async function</span> <span class="fn">page</span>() {
  <span class="kw">const</span> n = <span class="kw">await</span> save(<span class="str">"climbed it"</span>);
  mg_show(n.id, n.body);
}`,
    wire: `<span class="cm">// POST /_mg/save</span>
{
  <span class="str">"body"</span>: <span class="str">"climbed it"</span>
}

<span class="cm">// HTTP/1.1 200 OK · application/json</span>
{
  <span class="str">"id"</span>: <span class="num">1</span>,
  <span class="str">"body"</span>: <span class="str">"climbed it"</span>
}`
  };

  if (bridgeOut && bridgeTabs.length) {
    const showBridge = (key) => {
      bridgeOut.innerHTML = bridgeViews[key] || bridgeViews.c99;
      for (const b of bridgeTabs) {
        const active = b.dataset.bridgeTab === key;
        b.classList.toggle("active", active);
        b.setAttribute("aria-pressed", String(active));
      }
    };
    for (const b of bridgeTabs) {
      b.addEventListener("click", () => showBridge(b.dataset.bridgeTab));
    }
    showBridge("c99");
  }

  // ---- Diagnostics Switcher ----
  const diagTabs = Array.from(document.querySelectorAll("[data-diag-key]"));
  const diagModeBtn = document.getElementById("diag-llm-btn");
  const diagPre = document.getElementById("diag-preview");
  let diagKey = "beee";
  let diagLlm = false;

  const diagSamples = {
    beee: {
      human: `<span class="diag-err">slipped in main.mg:1:1 — file must start with beee "project-name"</span>

    1 | x = 12
      | <span class="diag-caret">^</span>

<span class="diag-try">  Try: beee "my-app"</span>`,
      llm: `<span class="diag-err">ERR main.mg:1:1 | file must start with beee "project-name" | fix: beee "my-app"</span>`
    },
    type: {
      human: `<span class="diag-err">slipped in calc.mg:4:5 — type mismatch on reassignment</span>

    4 | count = "twelve"
      |         <span class="diag-caret">^^^^^^^^</span>

<span class="diag-try">  Try: int</span>`,
      llm: `<span class="diag-err">ERR calc.mg:4:5 | type mismatch on reassignment | fix: int</span>`
    },
    quote: {
      human: `<span class="diag-err">slipped in hello.mg:2:7 — unterminated string literal</span>

    2 | print("mountain goat)
      |       <span class="diag-caret">^^^^^^^^^^^^^^^</span>

<span class="diag-try">  Try: close the string with "</span>`,
      llm: `<span class="diag-err">ERR hello.mg:2:7 | unterminated string literal | fix: close the string with "</span>`
    }
  };

  function renderDiag() {
    if (!diagPre) return;
    const item = diagSamples[diagKey] || diagSamples.beee;
    diagPre.innerHTML = diagLlm ? item.llm : item.human;
    if (diagModeBtn) {
      diagModeBtn.textContent = diagLlm ? "--llm on" : "--llm off";
      diagModeBtn.setAttribute("aria-pressed", String(diagLlm));
      diagModeBtn.classList.toggle("active", diagLlm);
    }
    for (const b of diagTabs) {
      const active = b.dataset.diagKey === diagKey;
      b.classList.toggle("active", active);
      b.setAttribute("aria-pressed", String(active));
    }
  }

  for (const b of diagTabs) {
    b.addEventListener("click", () => {
      diagKey = b.dataset.diagKey;
      renderDiag();
    });
  }
  if (diagModeBtn) {
    diagModeBtn.addEventListener("click", () => {
      diagLlm = !diagLlm;
      renderDiag();
    });
  }
  renderDiag();

  // ---- Copy Buttons on Code Blocks ----
  for (const btn of document.querySelectorAll(".copy-btn[data-copy-target]")) {
    btn.addEventListener("click", async () => {
      const target = document.getElementById(btn.dataset.copyTarget);
      if (!target) return;
      try {
        await navigator.clipboard.writeText(target.innerText);
        btn.textContent = "copied";
        btn.classList.add("copied");
        setTimeout(() => {
          btn.textContent = "copy";
          btn.classList.remove("copied");
        }, 1600);
      } catch (_) {}
    });
  }

  // ---- Mobile Chapter Drawer ----
  const drawer = document.getElementById("mobile-drawer");
  const mobileChapterBtn = document.getElementById("mobile-chapter-btn");

  function setDrawer(open) {
    if (!drawer || !mobileChapterBtn) return;
    drawer.classList.toggle("open", open);
    mobileChapterBtn.setAttribute("aria-expanded", String(open));
  }

  if (mobileChapterBtn && drawer) {
    mobileChapterBtn.addEventListener("click", () => {
      setDrawer(!drawer.classList.contains("open"));
    });
    for (const a of mobileLinks) {
      a.addEventListener("click", () => setDrawer(false));
    }
  }

  // ---- Command Search (/ and Cmd/Ctrl+K) ----
  const searchModal = document.getElementById("search-modal");
  const searchInput = document.getElementById("search-input");
  const searchResults = document.getElementById("search-results");
  const searchEsc = document.getElementById("search-esc");

  const searchIndex = [];

  for (const ch of chapters) {
    const h = ch.querySelector(".chapter-title");
    searchIndex.push({
      kind: "chapter",
      title: ch.dataset.label || (h ? h.textContent.trim() : ch.id),
      sub: (ch.querySelector(".chapter-lead") || {}).textContent?.trim() || "Section",
      target: "#" + ch.id,
      keywords: (ch.id + " " + (h ? h.textContent : "")).toLowerCase()
    });
  }

  for (const row of document.querySelectorAll("#builtins-table tbody tr")) {
    const cells = row.querySelectorAll("td");
    if (cells.length >= 3) {
      const sig = cells[0].textContent.trim();
      const alias = cells[1].textContent.trim();
      const desc = cells[2].textContent.trim();
      searchIndex.push({
        kind: "builtin",
        title: alias && alias !== "—" ? `${sig}  (${alias})` : sig,
        sub: desc,
        target: "#builtins",
        keywords: `${sig} ${alias} ${desc} ${row.dataset.cat || ""}`.toLowerCase()
      });
    }
  }

  for (const row of document.querySelectorAll("[data-search-item]")) {
    searchIndex.push({
      kind: row.dataset.searchKind || "ref",
      title: row.dataset.searchTitle || "",
      sub: row.dataset.searchSub || "",
      target: row.dataset.searchTarget || "#syntax",
      keywords: (row.dataset.searchKeywords || row.dataset.searchTitle || "").toLowerCase()
    });
  }

  let activeIdx = 0;
  let filtered = [];

  function jumpTo(target) {
    closeSearch();
    const el = document.querySelector(target);
    if (!el) return;
    el.scrollIntoView({ behavior: "smooth", block: "start" });
    el.classList.remove("flash-target");
    void el.offsetWidth;
    el.classList.add("flash-target");
  }

  function renderSearch(query) {
    if (!searchResults) return;
    const q = query.trim().toLowerCase();
    if (!q) {
      filtered = searchIndex.slice(0, 11);
    } else {
      const terms = q.split(/\s+/).filter(Boolean);
      filtered = searchIndex
        .map((item) => {
          const hay = (item.title + " " + item.sub + " " + item.keywords).toLowerCase();
          if (!terms.every((t) => hay.includes(t))) return null;
          let score = 0;
          if (item.title.toLowerCase().startsWith(q)) score += 10;
          if (item.title.toLowerCase().includes(q)) score += 5;
          if (item.kind === "builtin") score += 2;
          return { item, score };
        })
        .filter(Boolean)
        .sort((a, b) => b.score - a.score)
        .slice(0, 14)
        .map((x) => x.item);
    }

    activeIdx = 0;
    if (!filtered.length) {
      searchResults.innerHTML = `<li class="search-empty">nothing matched "${query.replace(/</g, "&lt;")}"</li>`;
      return;
    }

    searchResults.innerHTML = filtered
      .map((item, i) => `
        <li class="search-item" role="option" data-idx="${i}" aria-selected="${i === 0 ? "true" : "false"}">
          <div class="search-kind">${item.kind}</div>
          <div>
            <div class="search-title">${item.title}</div>
            <div class="search-sub">${item.sub}</div>
          </div>
        </li>
      `)
      .join("");

    for (const li of searchResults.querySelectorAll(".search-item")) {
      li.addEventListener("click", () => {
        const idx = parseInt(li.dataset.idx, 10);
        if (filtered[idx]) jumpTo(filtered[idx].target);
      });
    }
  }

  function openSearch() {
    if (!searchModal || !searchInput) return;
    setDrawer(false);
    searchModal.classList.add("open");
    searchInput.value = "";
    renderSearch("");
    setTimeout(() => searchInput.focus(), 10);
  }

  function closeSearch() {
    if (!searchModal) return;
    searchModal.classList.remove("open");
  }

  for (const btn of document.querySelectorAll("[data-open-search]")) {
    btn.addEventListener("click", openSearch);
  }
  if (searchEsc) searchEsc.addEventListener("click", closeSearch);
  if (searchModal) {
    searchModal.addEventListener("click", (e) => {
      if (e.target === searchModal) closeSearch();
    });
  }

  if (searchInput) {
    searchInput.addEventListener("input", () => renderSearch(searchInput.value));
    searchInput.addEventListener("keydown", (e) => {
      if (e.key === "ArrowDown") {
        e.preventDefault();
        if (filtered.length) activeIdx = (activeIdx + 1) % filtered.length;
      } else if (e.key === "ArrowUp") {
        e.preventDefault();
        if (filtered.length) activeIdx = (activeIdx - 1 + filtered.length) % filtered.length;
      } else if (e.key === "Enter") {
        e.preventDefault();
        if (filtered[activeIdx]) jumpTo(filtered[activeIdx].target);
        return;
      } else if (e.key === "Escape") {
        e.preventDefault();
        closeSearch();
        return;
      } else {
        return;
      }

      const items = searchResults.querySelectorAll(".search-item");
      items.forEach((li, i) => li.setAttribute("aria-selected", i === activeIdx ? "true" : "false"));
      if (items[activeIdx]) items[activeIdx].scrollIntoView({ block: "nearest" });
    });
  }

  document.addEventListener("keydown", (e) => {
    const tag = (document.activeElement && document.activeElement.tagName) || "";
    const inInput = tag === "INPUT" || tag === "TEXTAREA";

    if ((e.key === "k" || e.key === "K") && (e.metaKey || e.ctrlKey)) {
      e.preventDefault();
      if (searchModal && searchModal.classList.contains("open")) closeSearch();
      else openSearch();
      return;
    }

    if (e.key === "/" && !inInput && !e.metaKey && !e.ctrlKey && !e.altKey) {
      e.preventDefault();
      openSearch();
      return;
    }

    if (e.key === "Escape") {
      closeSearch();
      setDrawer(false);
    }
  });
})();
