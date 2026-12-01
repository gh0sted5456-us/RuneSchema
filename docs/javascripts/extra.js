function rsOnPage(callback) {
  if (typeof document$ !== "undefined") {
    document$.subscribe(callback);
  } else if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", callback, { once: true });
  } else {
    callback();
  }
}

// Keep external links safe without changing internal navigation.
rsOnPage(() => {
  document.querySelectorAll('.md-content a[href^="http"]').forEach((link) => {
    if (link.hostname !== window.location.hostname) {
      link.setAttribute("rel", "noopener noreferrer");
    }
  });
});

// Shared clipboard helper with accessible visual confirmation.
function rsCopyText(text, button) {
  const done = () => {
    if (!button) return;
    const prev = button.dataset.rsOrigLabel || button.textContent;
    button.dataset.rsOrigLabel = prev;
    button.dataset.copied = "1";
    button.textContent = "Copied";
    window.setTimeout(() => {
      button.dataset.copied = "0";
      button.textContent = prev;
    }, 1500);
  };
  if (navigator.clipboard && navigator.clipboard.writeText) {
    navigator.clipboard.writeText(text).then(done).catch(() => {});
  }
}

rsOnPage(() => {
  document.querySelectorAll("[data-rs-copy]").forEach((button) => {
    if (button.dataset.rsReady === "1") return;
    button.dataset.rsReady = "1";
    button.addEventListener("click", () => {
      rsCopyText(button.dataset.rsCopy || "", button);
    });
  });
});

const rsAskStopWords = new Set([
  "a","an","and","are","as","at","be","by","can","do","does","for","from","how",
  "i","if","in","is","it","my","of","on","or","the","this","to","use","what",
  "when","where","which","with"
]);

function rsAskNormalize(value) {
  return String(value || "")
    .toLowerCase()
    .replace(/[^a-z0-9_/$+.:-]+/g, " ")
    .replace(/\s+/g, " ")
    .trim();
}

function rsAskTokens(value) {
  return rsAskNormalize(value)
    .split(" ")
    .filter((token) => token.length > 1 && !rsAskStopWords.has(token));
}

function rsAskEscape(value) {
  const node = document.createElement("div");
  node.textContent = String(value || "");
  return node.innerHTML;
}

function rsAskSiteRoot() {
  const logo = document.querySelector("a.md-header__button.md-logo");
  return logo ? logo.href : new URL("./", window.location.href).href;
}

async function rsAskLoadIndex() {
  if (window.__runeSchemaSearchIndex) return window.__runeSchemaSearchIndex;
  const url = new URL("search/search_index.json", rsAskSiteRoot());
  const response = await fetch(url);
  if (!response.ok) throw new Error("search index unavailable");
  const payload = await response.json();
  window.__runeSchemaSearchIndex = payload.docs || [];
  return window.__runeSchemaSearchIndex;
}

function rsAskScore(query, record) {
  const q = rsAskNormalize(query);
  const tokens = rsAskTokens(query);
  const title = rsAskNormalize(record.title);
  const text = rsAskNormalize(record.text);
  const location = rsAskNormalize(record.location);
  let score = 0;

  if (title.includes(q) && q.length > 3) score += 80;
  if (text.includes(q) && q.length > 5) score += 45;

  for (const token of tokens) {
    if (title.includes(token)) score += 18;
    if (location.includes(token)) score += 10;
    if (text.includes(token)) score += 5;
  }

  const idMatch = String(record.title || "").match(/FAQ-[A-Z0-9]+-\d+/i);
  if (idMatch && q.includes(idMatch[0].toLowerCase())) score += 120;
  return score;
}

function rsAskShortAnswer(text) {
  const clean = String(text || "").replace(/\s+/g, " ").trim();
  if (clean.length <= 360) return clean;
  const clipped = clean.slice(0, 360);
  const sentence = clipped.lastIndexOf(". ");
  return (sentence > 180 ? clipped.slice(0, sentence + 1) : clipped + "…");
}

async function rsAskRun(root, question) {
  const status = root.querySelector("#rs-ask-status");
  const results = root.querySelector("#rs-ask-results");
  const query = String(question || "").trim();
  if (!query) {
    status.textContent = "Enter a question first.";
    results.innerHTML = "";
    return;
  }

  status.textContent = "Searching documented RuneSchema answers…";
  results.innerHTML = "";

  try {
    const docs = await rsAskLoadIndex();
    const faq = docs.filter((record) => /^FAQ-[A-Z0-9]+-\d+\b/i.test(String(record.title || "")));
    const ranked = faq
      .map((record) => ({ record, score: rsAskScore(query, record) }))
      .filter((item) => item.score > 0)
      .sort((a, b) => {
        if (b.score !== a.score) return b.score - a.score;
        const aExp = String(a.record.location || "").startsWith("experimental/") ? 1 : 0;
        const bExp = String(b.record.location || "").startsWith("experimental/") ? 1 : 0;
        return aExp - bExp;
      });

    // Deduplicate FAQ IDs across stable and experimental mirrors.
    const seen = new Set();
    const deduped = [];
    for (const item of ranked) {
      const id = (String(item.record.title).match(/FAQ-[A-Z0-9]+-\d+/i) || [item.record.location])[0].toUpperCase();
      if (seen.has(id)) continue;
      seen.add(id);
      deduped.push(item);
      if (deduped.length >= 5) break;
    }

    if (!deduped.length || deduped[0].score < 10) {
      const searchUrl = new URL(rsAskSiteRoot());
      searchUrl.searchParams.set("q", query);
      status.innerHTML = 'No strong FAQ match. <a href="' + searchUrl.href + '">Search the full documentation</a>.';
      return;
    }

    status.textContent = deduped.length === 1 ? "Best documented match:" : "Best documented matches:";
    results.innerHTML = deduped.map(({ record }, index) => {
      const id = (String(record.title).match(/FAQ-[A-Z0-9]+-\d+/i) || ["FAQ"])[0];
      const questionTitle = String(record.title).replace(/^FAQ-[A-Z0-9]+-\d+\s*[—:-]?\s*/i, "");
      const href = new URL(record.location, rsAskSiteRoot()).href;
      return '<article class="rs-ask-result' + (index === 0 ? ' rs-ask-result--best' : '') + '">' +
        '<div class="rs-ask-result__meta"><span class="rs-faq-id">' + rsAskEscape(id) + '</span>' +
        (index === 0 ? '<span class="rs-badge">Best match</span>' : '<span class="rs-badge rs-badge--neutral">Related</span>') + '</div>' +
        '<h3>' + rsAskEscape(questionTitle || record.title) + '</h3>' +
        '<p>' + rsAskEscape(rsAskShortAnswer(record.text)) + '</p>' +
        '<a href="' + href + '">Open the supporting answer →</a>' +
        '</article>';
    }).join("");
  } catch (error) {
    status.textContent = "The documentation search index could not be loaded.";
  }
}

function rsAskInit() {
  document.querySelectorAll("[data-rs-ask]").forEach((root) => {
    if (root.dataset.rsReady === "1") return;
    root.dataset.rsReady = "1";
    const input = root.querySelector("#rs-ask-input");
    const button = root.querySelector("#rs-ask-button");
    const run = () => rsAskRun(root, input && input.value);
    if (button) button.addEventListener("click", run);
    if (input) input.addEventListener("keydown", (event) => {
      if (event.key === "Enter") { event.preventDefault(); run(); }
    });
    root.querySelectorAll("[data-rs-question]").forEach((example) => {
      example.addEventListener("click", () => {
        if (input) input.value = example.dataset.rsQuestion || "";
        run();
      });
    });
    const params = new URLSearchParams(window.location.search);
    const initial = params.get("q");
    if (initial && input) { input.value = initial; run(); }
  });
}

rsOnPage(rsAskInit);

// Home Quick Guide Finder with category chips & keyboard navigation.
function rsFinderInit() {
  document.querySelectorAll("[data-rs-finder]").forEach((root) => {
    if (root.dataset.rsReady === "1") return;
    root.dataset.rsReady = "1";
    const input = root.querySelector(".rs-finder__input");
    const items = Array.from(root.querySelectorAll(".rs-finder__list li"));
    const chips = Array.from(root.querySelectorAll("[data-rs-cat]"));
    const empty = root.querySelector(".rs-finder__empty");
    const count = root.querySelector(".rs-finder__count");
    const clear = root.querySelector(".rs-finder__clear");
    if (!input || !empty) return;
    let activeCat = "all";

    const filter = () => {
      const words = rsAskNormalize(input.value).split(" ").filter(Boolean);
      let visible = 0;
      items.forEach((item) => {
        const cat = (item.dataset.rsCategory || "all").toLowerCase();
        const catOk = activeCat === "all" || cat === activeCat;
        const label = rsAskNormalize(item.textContent + " " + (item.dataset.rsKeywords || "") + " " + cat);
        const textOk = words.every((word) => label.includes(word));
        item.hidden = !(catOk && textOk);
        if (!item.hidden) visible++;
      });
      empty.hidden = visible !== 0;
      if (clear) clear.hidden = input.value.length === 0 && activeCat === "all";
      if (count) count.textContent = (words.length || activeCat !== "all")
        ? visible + (visible === 1 ? " matching guide" : " matching guides")
        : items.length + " quick guides · use site search for all documentation";
    };

    chips.forEach((chip) => {
      chip.addEventListener("click", () => {
        activeCat = (chip.dataset.rsCat || "all").toLowerCase();
        chips.forEach((other) => other.setAttribute("aria-pressed", String(other === chip)));
        filter();
      });
    });

    input.addEventListener("input", filter);
    if (clear) clear.addEventListener("click", () => {
      input.value = "";
      activeCat = "all";
      chips.forEach((chip) => chip.setAttribute("aria-pressed", String((chip.dataset.rsCat || "all") === "all")));
      filter();
      input.focus();
    });
    input.addEventListener("keydown", (event) => {
      if (event.key === "Escape") {
        input.value = "";
        filter();
        event.preventDefault();
      }
      if (event.key === "Enter") {
        const match = items.find((item) => !item.hidden);
        if (match) {
          event.preventDefault();
          match.querySelector("a").click();
        }
      }
    });
    filter();
  });
}

rsOnPage(rsFinderInit);

// Interactive Platform Quick-Start Switcher (Home & Install pages).
function rsPlatformsInit() {
  document.querySelectorAll("[data-rs-platforms]").forEach((root) => {
    if (root.dataset.rsReady === "1") return;
    root.dataset.rsReady = "1";
    const tabs = Array.from(root.querySelectorAll('[role="tab"]'));
    const panels = Array.from(root.querySelectorAll('[role="tabpanel"]'));
    if (!tabs.length || !panels.length) return;

    const select = (tab) => {
      const targetId = tab.getAttribute("aria-controls");
      tabs.forEach((item) => {
        const selected = item === tab;
        item.setAttribute("aria-selected", String(selected));
        item.tabIndex = selected ? 0 : -1;
      });
      panels.forEach((panel) => {
        panel.hidden = panel.id !== targetId;
      });
    };

    tabs.forEach((tab, index) => {
      tab.addEventListener("click", () => select(tab));
      tab.addEventListener("keydown", (event) => {
        if (event.key === "ArrowRight" || event.key === "ArrowLeft") {
          event.preventDefault();
          const next = tabs[(index + (event.key === "ArrowRight" ? 1 : tabs.length - 1)) % tabs.length];
          select(next);
          next.focus();
        }
      });
    });
  });
}

rsOnPage(rsPlatformsInit);

// Interactive Table / Directory Filter (Schemas & Loader Guide).
function rsTableFilterInit() {
  document.querySelectorAll("[data-rs-table-filter]").forEach((root) => {
    if (root.dataset.rsReady === "1") return;
    root.dataset.rsReady = "1";
    const input = root.querySelector(".rs-table-filter__input");
    const status = root.querySelector(".rs-table-filter__status");
    const chips = Array.from(root.querySelectorAll("[data-rs-filter-cat]"));
    const targetSelector = root.dataset.rsTableFilter;
    const rows = Array.from(document.querySelectorAll(targetSelector + " tbody tr"));
    if (!input || !rows.length) return;
    let activeCat = "all";

    const apply = () => {
      const words = rsAskNormalize(input.value).split(" ").filter(Boolean);
      let visible = 0;
      rows.forEach((row) => {
        const cat = (row.dataset.rsCat || "").toLowerCase();
        const catOk = activeCat === "all" || cat === activeCat;
        const text = rsAskNormalize(row.textContent + " " + cat);
        const textOk = words.every((word) => text.includes(word));
        row.hidden = !(catOk && textOk);
        if (!row.hidden) visible++;
      });
      if (status) {
        status.textContent = visible + " of " + rows.length + " entries shown";
      }
    };

    chips.forEach((chip) => {
      chip.addEventListener("click", () => {
        activeCat = (chip.dataset.rsFilterCat || "all").toLowerCase();
        chips.forEach((other) => other.setAttribute("aria-pressed", String(other === chip)));
        apply();
      });
    });
    input.addEventListener("input", apply);
    input.addEventListener("keydown", (event) => {
      if (event.key === "Escape") { input.value = ""; apply(); }
    });
    apply();
  });
}

rsOnPage(rsTableFilterInit);

// NOTE: build/tests/diagnostic-links.cjs slices the controller/init block below
// directly into a minimal Node VM mock DOM. Keep this block self-contained.
let rsCodeAnchorController;
function rsCodesInit() {
  const input = document.getElementById("rs-code-search");
  const count = document.getElementById("rs-code-count");
  const cards = Array.from(document.querySelectorAll(".rs-code-card"));
  if (!input || !count || input.dataset.rsReady) return;
  if (rsCodeAnchorController) rsCodeAnchorController.abort();
  rsCodeAnchorController = new AbortController();
  input.dataset.rsReady = "true";
  const filter = () => {
    const words = input.value.toLocaleLowerCase().trim().split(/\s+/).filter(Boolean);
    let visible = 0;
    cards.forEach((card) => {
      const text = card.textContent.toLocaleLowerCase();
      card.hidden = !words.every((word) => text.includes(word));
      if (!card.hidden) visible++;
    });
    count.textContent = visible ? visible + " of " + cards.length + " reference entries" : "No matching code. Try a code family or a shorter symptom.";
  };
  input.addEventListener("input", filter);
  input.addEventListener("keydown", (event) => {
    if (event.key === "Escape") { input.value = ""; filter(); }
  });
  // A direct code link must remain visible even after a previous search.
  const revealAnchor = () => {
    if (!input.isConnected) return;
    let id;
    try { id = decodeURIComponent(location.hash.slice(1)); } catch (_) { return; }
    const anchor = document.getElementById(id);
    if (!anchor || !anchor.closest(".rs-code-card")) return;
    input.value = "";
    filter();
    anchor.scrollIntoView({ block: "start" });
  };
  window.addEventListener("hashchange", revealAnchor, { signal: rsCodeAnchorController.signal });
  filter();
  revealAnchor();
}
rsOnPage(rsCodesInit);

// Progressive enhancements for the Diagnostic Code Explorer (severity/namespace
// filter chips, empty-family heading collapse, badges, and copy actions).
function rsCodesEnhance() {
  const tools = document.querySelector(".rs-code-tools");
  const input = document.getElementById("rs-code-search");
  const count = document.getElementById("rs-code-count");
  const catalogue = document.querySelector(".rs-code-catalogue");
  if (!tools || !input || !count || !catalogue || tools.dataset.rsEnhanced === "1") return;
  tools.dataset.rsEnhanced = "1";

  const cards = Array.from(catalogue.querySelectorAll(".rs-code-card"));
  const headings = Array.from(catalogue.querySelectorAll("h2"));
  if (!cards.length) return;

  // Decorate each card once with severity/namespace pills and copy buttons.
  cards.forEach((card) => {
    const heading = card.querySelector("h3");
    if (!heading || card.querySelector(".rs-code-card__toolbar")) return;
    const code = card.dataset.rsCode || "";
    const sev = (card.dataset.rsSeverity || "").toLowerCase();
    const ns = card.dataset.rsNamespace === "structured"
      ? "structured"
      : (heading.id && heading.id.startsWith("bridge-") ? "bridge" : "legacy");
    card.dataset.rsKind = ns;

    const bar = document.createElement("div");
    bar.className = "rs-code-card__toolbar";

    if (sev) {
      const sevBadge = document.createElement("span");
      sevBadge.className = "rs-badge " + (sev === "error" ? "rs-badge--err" : sev === "warning" ? "rs-badge--amber" : "rs-badge--info");
      sevBadge.textContent = sev;
      bar.appendChild(sevBadge);
    }
    const nsBadge = document.createElement("span");
    nsBadge.className = "rs-badge rs-badge--neutral";
    nsBadge.textContent = ns;
    bar.appendChild(nsBadge);

    const actions = document.createElement("div");
    actions.className = "rs-code-card__actions";
    if (code) {
      const copyCode = document.createElement("button");
      copyCode.type = "button";
      copyCode.className = "rs-copy-btn";
      copyCode.textContent = "Copy code";
      copyCode.addEventListener("click", () => rsCopyText(code, copyCode));
      actions.appendChild(copyCode);
    }
    if (heading.id) {
      const copyLink = document.createElement("button");
      copyLink.type = "button";
      copyLink.className = "rs-copy-btn";
      copyLink.textContent = "Copy link";
      copyLink.addEventListener("click", () => {
        const url = new URL("#" + heading.id, window.location.href).href;
        rsCopyText(url, copyLink);
      });
      actions.appendChild(copyLink);
    }
    bar.appendChild(actions);
    card.insertBefore(bar, heading);
  });

  // Build severity + namespace filter bar.
  const bar = document.createElement("div");
  bar.className = "rs-code-filters";
  bar.innerHTML =
    '<div class="rs-code-filters__group" role="group" aria-label="Filter by severity">' +
      '<span class="rs-code-filters__label">Severity</span>' +
      '<button type="button" class="rs-chip" data-rs-sev="all" aria-pressed="true">All</button>' +
      '<button type="button" class="rs-chip rs-chip--err" data-rs-sev="error" aria-pressed="false">Error</button>' +
      '<button type="button" class="rs-chip rs-chip--warn" data-rs-sev="warning" aria-pressed="false">Warning</button>' +
      '<button type="button" class="rs-chip rs-chip--info" data-rs-sev="info" aria-pressed="false">Info</button>' +
    '</div>' +
    '<div class="rs-code-filters__group" role="group" aria-label="Filter by namespace">' +
      '<span class="rs-code-filters__label">Family</span>' +
      '<button type="button" class="rs-chip" data-rs-kind="all" aria-pressed="true">All</button>' +
      '<button type="button" class="rs-chip" data-rs-kind="structured" aria-pressed="false">Structured</button>' +
      '<button type="button" class="rs-chip" data-rs-kind="legacy" aria-pressed="false">Legacy</button>' +
      '<button type="button" class="rs-chip" data-rs-kind="bridge" aria-pressed="false">Bridge</button>' +
    '</div>';
  tools.insertBefore(bar, count);

  let activeSev = "all";
  let activeKind = "all";

  const applyAll = () => {
    const words = input.value.toLocaleLowerCase().trim().split(/\s+/).filter(Boolean);
    let visible = 0;
    cards.forEach((card) => {
      const sev = (card.dataset.rsSeverity || "").toLowerCase();
      const kind = (card.dataset.rsKind || "legacy").toLowerCase();
      const sevOk = activeSev === "all" || sev === activeSev;
      const kindOk = activeKind === "all" || kind === activeKind;
      const textOk = words.every((word) => card.textContent.toLocaleLowerCase().includes(word));
      card.hidden = !(sevOk && kindOk && textOk);
      if (!card.hidden) visible++;
    });

    // Hide family h2 headings that currently have no visible cards beneath them.
    headings.forEach((h2) => {
      let node = h2.nextElementSibling;
      let anyVisible = false;
      while (node && node.tagName !== "H2") {
        if (node.classList.contains("rs-code-card") && !node.hidden) {
          anyVisible = true;
          break;
        }
        node = node.nextElementSibling;
      }
      h2.hidden = !anyVisible;
    });

    count.textContent = visible
      ? visible + " of " + cards.length + " reference entries"
      : "No matching code. Try clearing a filter or searching a shorter symptom.";
  };

  bar.querySelectorAll("[data-rs-sev]").forEach((btn) => {
    btn.addEventListener("click", () => {
      activeSev = btn.dataset.rsSev || "all";
      bar.querySelectorAll("[data-rs-sev]").forEach((b) => b.setAttribute("aria-pressed", String(b === btn)));
      applyAll();
    });
  });
  bar.querySelectorAll("[data-rs-kind]").forEach((btn) => {
    btn.addEventListener("click", () => {
      activeKind = btn.dataset.rsKind || "all";
      bar.querySelectorAll("[data-rs-kind]").forEach((b) => b.setAttribute("aria-pressed", String(b === btn)));
      applyAll();
    });
  });

  input.addEventListener("input", applyAll);
  input.addEventListener("keydown", (event) => {
    if (event.key === "Escape") {
      activeSev = "all";
      activeKind = "all";
      bar.querySelectorAll("[data-rs-sev]").forEach((b) => b.setAttribute("aria-pressed", String(b.dataset.rsSev === "all")));
      bar.querySelectorAll("[data-rs-kind]").forEach((b) => b.setAttribute("aria-pressed", String(b.dataset.rsKind === "all")));
      applyAll();
    }
  });
  window.addEventListener("hashchange", () => {
    if (!tools.isConnected) return;
    activeSev = "all";
    activeKind = "all";
    bar.querySelectorAll("[data-rs-sev]").forEach((b) => b.setAttribute("aria-pressed", String(b.dataset.rsSev === "all")));
    bar.querySelectorAll("[data-rs-kind]").forEach((b) => b.setAttribute("aria-pressed", String(b.dataset.rsKind === "all")));
    applyAll();
  });
}

rsOnPage(rsCodesEnhance);
