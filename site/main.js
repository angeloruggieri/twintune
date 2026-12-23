// Twintune website: EN/IT toggle and download links.
// English lives in the HTML (readable without JS); this file holds the Italian.
(function () {
  "use strict";

  var IT = {
    "f.web": "MP3, 192 kbit/s",
    "f.one": "MP3, 128 kbit/s",
    "f.cut": "Mancano i primi 7 secondi",
    "f.live": "Più lento del 2%",
    "f.cover": "Un altro arrangiamento",
    "feat.live.t": "Risultati durante l’analisi",
    "feat.live.b": "Ascolta, segna e sposta i file mentre il resto della libreria è ancora in analisi.",
    "feat.listen.t": "Confronto all’ascolto",
    "feat.listen.b": "Spazio passa da una copia all’altra nello stesso punto del brano, a volume pareggiato.",
    "feat.speed.t": "Altre velocità e tonalità",
    "feat.speed.b": "Trova copie fino al 10% più veloci o più lente, o distanti fino a due semitoni.",
    "feat.groups.t": "Gruppi di cartelle",
    "feat.groups.b": "Confronta i nuovi download con la libreria senza confrontare la libreria con sé stessa.",
    "feat.hist.t": "Cronologia e ripristino",
    "feat.hist.b": "I file spostati o messi nel Cestino sono elencati nella cronologia e si possono ripristinare.",
    "feat.cache.t": "Cache compatta",
    "feat.cache.b": "Circa 9 KB per brano. La ricerca successiva analizza solo i file nuovi o modificati.",
    "feat.tags.t": "Modifica dei tag",
    "feat.tags.b": "Modifica più brani insieme o copia i tag da un brano simile.",
    "feat.bar.t": "Tastiera e Touch Bar",
    "feat.bar.b": "I comandi principali hanno una scorciatoia, e i controlli Touch Bar sui Mac che ne sono dotati.",
    "feat.priv.t": "Nessuna connessione di rete",
    "feat.priv.b": "L’analisi avviene sul Mac. L’app non apre connessioni di rete.",
    "nav.how": "Come funziona",
    "nav.quality": "Qualità",
    "nav.features": "Funzioni",
    "nav.download": "Scarica",
    "hero.title": "Trova i duplicati nella tua libreria musicale.",
    "hero.lead": "Un’app per Mac che confronta l’audio dei brani, elenca copie e versioni simili e mostra quale file ha la qualità migliore.",
    "dl.mac": "Scarica per macOS",
    "hero.how": "Scopri come funziona ›",
    "hero.req": "macOS 14 o successivo, Apple Silicon. Versione a riga di comando per Windows e Linux.",
    "alt.list": "Twintune: un brano con le sue copie, la similarità e il confronto con il riferimento",
    "how.eyebrow": "Come funziona",
    "how.title": "Due misure di similarità.",
    "how.body": "Precise riconosce la stessa registrazione in qualsiasi formato. Content confronta l’armonia, quindi trova anche versioni dal vivo e cover. Questi sono i risultati di cinque file confrontati con il FLAC originale.",
    "how.note": "Valori misurati con Twintune su un brano generato. Con le impostazioni predefinite una coppia viene elencata da 65% Precise o 85% Content.",
    "mark.eyebrow": "Segna i duplicati",
    "mark.title": "Decidi quale file tenere.",
    "mark.body": "Ordina i criteri: qualità, tag, formato, bitrate, cartella, data. Twintune segna le altre copie e puoi controllare l’elenco prima di spostarle nel Cestino.",
    "alt.mark": "Segna i duplicati: condizioni richieste e criteri",
    "q.eyebrow": "Qualità",
    "q.title": "Una valutazione per ogni brano.",
    "q.body": "La valutazione considera banda reale, bitrate, clipping e altri difetti. Un FLAC ricavato da un MP3, o un file a 320 kbit/s ricavato da uno a 128, riceve una valutazione più bassa.",
    "alt.quality": "Il controllo qualità con una valutazione per ogni brano",
    "feat.title": "Funzioni",
    "dl.title": "Gratuito e open source.",
    "dl.body": "L’installer copia Twintune in Applicazioni. La versione portable funziona da qualsiasi cartella e vi conserva i dati.",
    "dl.pkg": "Installer",
    "dl.zip": "Versione portable (.zip)",
    "sys.cli": "Versione a riga di comando",
    "sys.app": "App per Windows e Linux",
    "dl.fine": "I pacchetti non sono firmati, quindi macOS e Windows li bloccano la prima volta: <a href=\"https://github.com/angeloruggieri/twintune#installazione\">passaggi nel README</a>. Ogni release include i checksum SHA-256 e un’attestazione di build.",
    "foot.license": "Licenza MIT.",
    "foot.issues": "Segnala un problema"
  };

  var nodes = document.querySelectorAll("[data-i18n]");
  var images = document.querySelectorAll("[data-alt]");
  var EN = {};
  nodes.forEach(function (n) { EN[n.getAttribute("data-i18n")] = n.innerHTML; });
  images.forEach(function (n) { EN[n.getAttribute("data-alt")] = n.alt; });

  // Same key as the OBS plugin sites: one origin, one language choice.
  function store(lang) { try { localStorage.setItem("sb-lang", lang); } catch (e) { /* private mode */ } }
  function stored() { try { return localStorage.getItem("sb-lang"); } catch (e) { return null; } }

  function setLang(lang) {
    var dict = lang === "it" ? IT : EN;
    nodes.forEach(function (n) {
      var v = dict[n.getAttribute("data-i18n")];
      if (v !== undefined && n.innerHTML !== v) n.innerHTML = v;
    });
    images.forEach(function (n) { n.alt = dict[n.getAttribute("data-alt")]; });
    document.querySelectorAll("[data-shot]").forEach(function (p) {
      var base = "img/" + p.getAttribute("data-shot") + "-" + lang;
      p.querySelector("source").setAttribute("srcset", base + "-dark.png");
      p.querySelector("img").setAttribute("src", base + "-light.png");
    });
    document.documentElement.lang = lang;
    document.querySelectorAll(".lang button").forEach(function (b) {
      b.setAttribute("aria-pressed", String(b.getAttribute("data-lang") === lang));
    });
  }

  document.querySelectorAll(".lang button").forEach(function (b) {
    b.addEventListener("click", function () {
      var lang = b.getAttribute("data-lang");
      store(lang);
      setLang(lang);
    });
  });
  setLang(stored() || ((navigator.language || "").toLowerCase().indexOf("it") === 0 ? "it" : "en"));

  // The buttons open the release page; once GitHub answers they point straight at the files.
  if (!window.fetch) return;
  var FILES = { pkg: /-macos-arm64\.pkg$/, zip: /-macos-arm64-portable\.zip$/, exe: /-setup\.exe$/, winzip: /-windows-x64-portable\.zip$/,
    deb: /\.deb$/, tar: /-linux-x86_64-portable\.tar\.gz$/ };
  fetch("https://api.github.com/repos/angeloruggieri/twintune/releases/latest", { headers: { Accept: "application/vnd.github+json" } })
    .then(function (r) { return r.ok ? r.json() : null; })
    .then(function (rel) {
      if (!rel || !rel.assets) return;
      document.querySelector("[data-version]").textContent = " · " + rel.tag_name;
      document.querySelectorAll("[data-dl]").forEach(function (b) {
        var f = rel.assets.filter(function (a) { return FILES[b.getAttribute("data-dl")].test(a.name); })[0];
        if (f) b.href = f.browser_download_url;
      });
    })
    .catch(function () { /* the release page stays */ });
})();
