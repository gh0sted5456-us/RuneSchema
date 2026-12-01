---
hide:
  - toc
---

<section class="rs-page-hero" aria-labelledby="ask-title">
  <span class="rs-badge">Curated Documentation Answerer</span>
  <h1 id="ask-title">Ask RuneSchema</h1>
  <p class="rs-hub-lead">Ask a plain-language question about RuneSchema loaders, authoring contracts, or behavior. Answers come strictly from verified FAQ entries in the documentation and link directly to the supporting reference section.</p>
</section>

<div class="rs-ask" data-rs-ask>
  <label class="rs-ask__label" for="rs-ask-input">What would you like to know?</label>
  <div class="rs-ask__row">
    <input id="rs-ask-input" class="rs-ask__input" type="search"
      placeholder="Example: Can /raw edit any DataTable?" autocomplete="off">
    <button id="rs-ask-button" class="md-button md-button--primary" type="button">Search FAQs</button>
  </div>
  <div class="rs-ask__examples">
    <span>Try:</span>
    <button type="button" data-rs-question="Can /raw edit any DataTable?">raw DataTables</button>
    <button type="button" data-rs-question="Does placing a recipe unlock it?">recipe unlocks</button>
    <button type="button" data-rs-question="Can blueprints create a new Blueprint class?">Blueprint classes</button>
    <button type="button" data-rs-question="Can an NPC act as a merchant?">NPC merchants</button>
    <button type="button" data-rs-question="What is PersistenceID used for?">PersistenceID</button>
    <button type="button" data-rs-question="How do spawns work in multiplayer?">multiplayer spawns</button>
  </div>
  <div id="rs-ask-status" class="rs-ask__status" aria-live="polite"></div>
  <div id="rs-ask-results" class="rs-ask__results"></div>
</div>

## How this works

- Searches curated FAQ entries with stable IDs such as `FAQ-RAW-001` or `FAQ-NPC-001` (deduplicated across channels).
- Ranks matches across question text, loader names, and supporting documentation.
- Links directly to the authoritative loader reference section, or falls back to full site search when no FAQ matches strongly.
- Intentionally a **deterministic documentation lookup**, not a generative chatbot — it never invents undocumented RuneSchema behavior.

## Search tips

Include the loader name when you know it (`raw`, `assets`, `recipes`, `npc`, `spawns`, `vendors`, `quests`, `blueprints`) or native terms like `DataTable`, `PersistenceID`, `DataHandle`, `Niagara`, and `GameplayEffect`. For log warnings or error IDs (`RS-...`), use the [Diagnostic Code Explorer](ERROR-CODES.md).
