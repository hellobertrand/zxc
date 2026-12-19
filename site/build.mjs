#!/usr/bin/env node
// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */
// Static site generator for libzxc.org.
//
//   node build.mjs            -> writes ./dist
//   node build.mjs --serve    -> builds, then serves ./dist on http://localhost:8080
//
// Inputs read from the zxc repository (the parent folder, or REPO_ROOT), so the
// site never drifts from the code:
//   include/zxc_constants.h   library version
//   docs/*.md, src/cli/zxc.1.md  documentation pages (docs/man/ in older releases)
//   docs/images/*             figures referenced by the docs
//   CHANGELOG (or CHANGELOG.md in releases before the rename)  changelog page
//   docs/Doxyfile.in, include/, src/lib/
//                             Doxygen reference in /docs/doxygen/ (needs doxygen)
//   site/src/**               landing page, styles, scripts, fonts, benchmark data
//
// Only dependency: `marked` (Markdown -> HTML). Highlighting, slugs, link
// rewriting and the sitemap are done here, with no other packages.

import { readFile, writeFile, mkdir, rm, cp, stat } from "node:fs/promises";
import { createHash } from "node:crypto";
import { existsSync } from "node:fs";
import { spawnSync } from "node:child_process";
import { createServer } from "node:http";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { Marked } from "marked";

const SITE = path.dirname(fileURLToPath(import.meta.url));
// The zxc repository this site lives in (its parent folder by default). CI points
// REPO_ROOT at a checkout of the latest release tag, so the docs match the release.
const REPO = path.resolve(process.env.REPO_ROOT || path.join(SITE, ".."));
const SRC = path.join(SITE, "src");
const OUT = path.join(SITE, "dist");
const SITE_URL = (process.env.SITE_URL || "https://libzxc.org").replace(/\/$/, "");
const GH = "https://github.com/hellobertrand/zxc";
const BRANCH = process.env.SOURCE_BRANCH || "main";

// ---------------------------------------------------------------------------
// Documentation pages. Order here is the order in the sidebar and on /docs/.
// ---------------------------------------------------------------------------
// CHANGELOG since 0.15.0; older release tags, which CI may build from, have CHANGELOG.md.
const CHANGELOG = existsSync(path.join(REPO, "CHANGELOG")) ? "CHANGELOG" : "CHANGELOG.md";
// The man page moved from docs/man/ to src/cli/; older release tags have the former.
const MANPAGE = existsSync(path.join(REPO, "src/cli/zxc.1.md")) ? "src/cli/zxc.1.md" : "docs/man/zxc.1.md";

const DOCS = [
  { group: "Guides", slug: "whitepaper", file: "docs/WHITEPAPER.md", title: "Whitepaper",
    blurb: "Why an asymmetric codec, how the bitstream is laid out, and where the speed comes from." },
  { group: "Guides", slug: "examples", file: "docs/EXAMPLES.md", title: "Examples",
    blurb: "Complete programs for the buffer, stream, context, seekable and dictionary APIs." },
  { group: "Guides", slug: "install", file: "docs/INSTALL.md", title: "Integration",
    blurb: "Vendoring ZXC, building as a subproject, and embedding it in another build." },
  { group: "Guides", slug: "migration", file: "docs/MIGRATION.md", title: "Migration",
    blurb: "Upgrading between releases and converting archives across format versions." },
  { group: "Reference", slug: "api", file: "docs/API.md", title: "API reference",
    blurb: "Every public function, type, constant and error code, with ABI rules." },
  { group: "Reference", slug: "cli", file: MANPAGE, title: "CLI manual",
    blurb: "The zxc(1) manual page: modes, options, exit codes." },
  { group: "Reference", slug: "format", file: "docs/FORMAT.md", title: "Format specification",
    blurb: "The on-disk wire format, precise enough to write an independent decoder." },
  { group: "Project", slug: "changelog", file: CHANGELOG, title: "Changelog",
    blurb: "What changed in each release." },
];
const DOC_BY_FILE = new Map(DOCS.map((d) => [d.file, d]));
// Links to either name reach the changelog page.
for (const f of ["CHANGELOG", "CHANGELOG.md"]) DOC_BY_FILE.set(f, DOC_BY_FILE.get(CHANGELOG));
for (const f of ["src/cli/zxc.1.md", "docs/man/zxc.1.md"]) DOC_BY_FILE.set(f, DOC_BY_FILE.get(MANPAGE));

// The Doxygen reference: generated HTML, listed on /docs/ but outside the page chain.
// It has no link back to the site, so it opens in a new tab.
const DOXYGEN = { group: "Reference", href: "/docs/doxygen/", title: "Doxygen reference", newTab: true,
  blurb: "Generated from the headers and sources: every symbol with its documentation and source, searchable." };

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
const esc = (s) => String(s)
  .replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
const unesc = (s) => String(s)
  .replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&quot;/g, '"').replace(/&#39;/g, "'").replace(/&amp;/g, "&");
const attrJson = (o) => esc(JSON.stringify(o));
const reEscape = (s) => String(s).replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
const fmt = (n) => (n >= 100 ? Math.round(n).toLocaleString("en-US") : String(n));

/** GitHub-compatible heading slug, so anchors written for GitHub keep working. */
function slugify(text) {
  return text.trim().toLowerCase()
    .replace(/[^\p{L}\p{M}\p{N}\p{Pc} -]/gu, "")
    .replace(/ /g, "-");
}

async function readRepo(rel) {
  return readFile(path.join(REPO, rel), "utf8");
}

// ---------------------------------------------------------------------------
// Syntax highlighting (tiny, dependency-free, good enough for docs snippets)
// ---------------------------------------------------------------------------
const C_KW = new Set(("auto break case char const continue default do double else enum extern float for goto if " +
  "inline int long register restrict return short signed sizeof static struct switch typedef union unsigned void " +
  "volatile while bool true false NULL size_t ssize_t uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t " +
  "int64_t uintptr_t FILE _Bool _Static_assert static_assert " +
  // rust / go / js / ts, for the bindings snippets
  "fn let mut use pub impl match mod crate self Self struct trait where as ref move loop in " +
  "func package import var type range defer go chan map interface nil " +
  "function const let await async new return export from require this undefined class extends").split(" "));
const PY_KW = new Set(("and as assert async await break class continue def del elif else except False finally for " +
  "from global if import in is lambda None nonlocal not or pass raise return True try while with yield").split(" "));

const LANGS = {
  clike: [
    [/\/\/[^\n]*/y, "com"],
    [/\/\*[\s\S]*?\*\//y, "com"],
    [/^[ \t]*#[ \t]*\w+[^\n]*/my, "pp"],
    [/"(?:\\.|[^"\\\n])*"/y, "str"],
    [/'(?:\\.|[^'\\\n])+'/y, "str"],
    [/\b(?:0x[0-9a-fA-F]+|\d+(?:\.\d+)?)(?:[uUlLfF]*)\b/y, "num"],
    [/[A-Za-z_]\w*(?=\s*\()/y, "fn"],
    [/[A-Za-z_]\w*/y, (w) => (C_KW.has(w) ? "kw" : null)],
  ],
  sh: [
    [/(?:^|(?<=\s))#[^\n]*/my, "com"],
    [/"(?:\\.|[^"\\])*"/y, "str"],
    [/'[^']*'/y, "str"],
    [/(?:^|(?<=[|;&]\s*)|(?<=\$\())[ \t]*(?:sudo[ \t]+)?[A-Za-z_][\w.-]*/my, "fn"],
    [/(?<=\s)--?[A-Za-z][\w-]*/y, "kw"],
  ],
  py: [
    [/#[^\n]*/y, "com"],
    [/"""[\s\S]*?"""|'''[\s\S]*?'''/y, "str"],
    [/[bf]?"(?:\\.|[^"\\\n])*"|[bf]?'(?:\\.|[^'\\\n])*'/y, "str"],
    [/\b\d+(?:\.\d+)?\b/y, "num"],
    [/[A-Za-z_]\w*(?=\s*\()/y, "fn"],
    [/[A-Za-z_]\w*/y, (w) => (PY_KW.has(w) ? "kw" : null)],
  ],
  cmake: [
    [/#[^\n]*/y, "com"],
    [/"(?:\\.|[^"\\])*"/y, "str"],
    [/[A-Za-z_]\w*(?=\s*\()/y, "fn"],
    [/\b[A-Z][A-Z0-9_]{2,}\b/y, "kw"],
  ],
  json: [
    [/"(?:\\.|[^"\\])*"(?=\s*:)/y, "fn"],
    [/"(?:\\.|[^"\\])*"/y, "str"],
    [/-?\b\d+(?:\.\d+)?\b/y, "num"],
    [/\b(?:true|false|null)\b/y, "kw"],
  ],
  ini: [
    [/[;#][^\n]*/y, "com"],
    [/^\[[^\]\n]*\]/my, "kw"],
    [/^[\w.-]+(?=\s*=)/my, "fn"],
  ],
};
const LANG_ALIAS = {
  c: "clike", h: "clike", cpp: "clike", "c++": "clike", rust: "clike", rs: "clike", go: "clike",
  js: "clike", javascript: "clike", ts: "clike", typescript: "clike", mjs: "clike",
  sh: "sh", bash: "sh", shell: "sh", console: "sh", zsh: "sh",
  python: "py", py: "py", cmake: "cmake", meson: "py", json: "json", ini: "ini", toml: "ini",
};

function highlight(code, lang) {
  const rules = LANGS[LANG_ALIAS[(lang || "").toLowerCase()]];
  if (!rules) return esc(code);
  let out = "", i = 0, plain = "";
  const flush = () => { if (plain) { out += esc(plain); plain = ""; } };
  outer: while (i < code.length) {
    for (const [re, cls] of rules) {
      re.lastIndex = i;
      const m = re.exec(code);
      if (m && m.index === i && m[0].length) {
        const c = typeof cls === "function" ? cls(m[0]) : cls;
        if (c) { flush(); out += `<span class="tok-${c}">${esc(m[0])}</span>`; }
        else plain += m[0];
        i += m[0].length;
        continue outer;
      }
    }
    plain += code[i++];
  }
  flush();
  return out;
}

/** Highlight every <pre class="code" data-lang=".."><code>..</code></pre> in hand-written HTML. */
function highlightHtml(html) {
  return html.replace(/<pre class="code" data-lang="([\w+-]+)"><code>([\s\S]*?)<\/code><\/pre>/g,
    (_, lang, body) => `<pre class="code" data-lang="${lang}"><code>${highlight(unesc(body), lang)}</code></pre>`);
}

// ---------------------------------------------------------------------------
// Markdown rendering with repo-aware links and GitHub-style anchors
// ---------------------------------------------------------------------------
function makeMarkdown(doc) {
  const seen = new Map();
  const toc = [];
  let title = null;
  let shiftHeadings = false;
  const baseDir = path.posix.dirname(doc.file);

  function uniqueSlug(text) {
    const base = slugify(text);
    const n = seen.get(base) || 0;
    seen.set(base, n + 1);
    return n ? `${base}-${n}` : base;
  }

  function rewriteHref(href, { image = false } = {}) {
    if (!href) return href;
    if (/^(?:[a-z]+:|#|\/\/)/i.test(href)) {
      // Absolute links back into this repository's docs -> local pages.
      const m = href.match(/^https:\/\/github\.com\/hellobertrand\/zxc\/blob\/[^/]+\/([^#?]+)(#.*)?$/);
      if (m && DOC_BY_FILE.has(m[1])) return `/docs/${DOC_BY_FILE.get(m[1]).slug}/${m[2] || ""}`;
      return href;
    }
    const [rel, hash = ""] = href.split("#");
    const target = path.posix.normalize(path.posix.join(baseDir, decodeURI(rel)));
    const anchor = hash ? `#${hash}` : "";
    if (DOC_BY_FILE.has(target)) return `/docs/${DOC_BY_FILE.get(target).slug}/${anchor}`;
    if (target === "README.md") {
      // README sections that exist on the landing page; anything else stays on GitHub.
      const onLanding = { "": "", installation: "#download", benchmarks: "#benchmarks", "quick-start": "#start",
        "compression-levels": "#levels", "language-bindings": "#bindings", "safety--quality": "#quality" };
      return hash in onLanding ? `/${onLanding[hash]}` : `${GH}/blob/${BRANCH}/README.md${anchor}`;
    }
    if (target.startsWith("docs/images/")) return `/${target}`;
    if (target.startsWith("..")) return href;
    const kind = image ? "raw" : (path.posix.extname(target) ? "blob" : "tree");
    return `${GH}/${kind}/${BRANCH}/${target}${anchor}`;
  }

  const marked = new Marked({ gfm: true, breaks: doc.slug === "changelog" });
  marked.use({
    renderer: {
      heading({ tokens, depth }) {
        const inner = this.parser.parseInline(tokens);
        const plain = Object.create(this.parser.textRenderer);
        plain.html = () => "";
        plain.image = () => "";
        const text = unesc(this.parser.parseInline(tokens, plain));
        if (depth === 1 && title === null) { title = text; return ""; }
        if (shiftHeadings) depth = Math.min(depth + 1, 6);
        const id = uniqueSlug(text);
        if (depth === 2 || (depth === 3 && doc.slug !== "changelog" && doc.slug !== "api")) {
          toc.push({ depth, id, text });
        }
        const anchor = depth > 1 ? `<a class="anchor" href="#${id}" aria-label="Link to this section">#</a>` : "";
        return `<h${depth} id="${esc(id)}">${inner}${anchor}</h${depth}>\n`;
      },
      code({ text, lang }) {
        const l = (lang || "").split(/\s+/)[0];
        return `<pre class="code"${l ? ` data-lang="${esc(l)}"` : ""}><code>${highlight(text, l)}</code></pre>\n`;
      },
      link({ href, title: t, tokens }) {
        const inner = this.parser.parseInline(tokens);
        const h = rewriteHref(href);
        const ext = /^https?:/.test(h) ? ' rel="noopener"' : "";
        return `<a href="${esc(h)}"${t ? ` title="${esc(t)}"` : ""}${ext}>${inner}</a>`;
      },
      image({ href, title: t, text }) {
        return `<img src="${esc(rewriteHref(href, { image: true }))}" alt="${esc(text)}"${t ? ` title="${esc(t)}"` : ""} loading="lazy">`;
      },
      table(token) {
        // Let marked build the table, then wrap it so wide tables scroll on phones.
        const html = marked.Renderer.prototype.table.call(this, token);
        return `<div class="table-scroll">${html}</div>\n`;
      },
    },
  });

  return {
    render(md) {
      // The sidebar already lists every section: drop hand-written TOCs.
      let src = md.replace(/^#{2,3}\s+(?:Table of Contents|Contents)\s*\n[\s\S]*?(?=^#{1,6}\s|^---\s*$)/im, "");
      if (doc.slug === "changelog") {
        // The plain-text CHANGELOG has no Markdown headings: make each
        // "[v0.15.0] - date" or "Unreleased" line a section.
        src = src.replace(/^(\[v\d+\.\d+\.\d+\] - .*|Unreleased)$/gm, "## $1");
        // Link PR / issue references to GitHub.
        src = src.replace(/\(#(\d+)\)/g, `([#$1](${GH}/pull/$1))`);
      }
      // RFC-style source (FORMAT.md since the IETF draft): sections are H1
      // after the title, so render each heading one level down. Decided per
      // file because Pages may build from a release whose FORMAT.md predates it.
      shiftHeadings = marked.lexer(src).filter((t) => t.type === "heading" && t.depth === 1).length > 1;
      const html = marked.parse(src);
      return { html, toc, title };
    },
  };
}

// Content hashes for cache busting, so CSS/JS can be cached as immutable.
const ASSET_V = { css: "", js: "" };
// Filled in by build(): shown by starCount().
const META = { version: "", releaseDate: "", stars: null };

// ---------------------------------------------------------------------------
// Page chrome (masthead with navigation, footer)
// ---------------------------------------------------------------------------
const NAV = [
  ["/#benchmarks", "Benchmarks"],
  ["/docs/", "Docs"],
  ["/docs/format/", "Format"],
  ["/#bindings", "Bindings"],
  ["/#used-by", "Used by"],
  null, // separator
  ["/#download", "Download"],
  ["/docs/changelog/", "Changelog"],
  ["/#help", "Help"],
  [GH, "Source (GitHub)"],
];

const GH_MARK = `<svg viewBox="0 0 16 16" width="16" height="16" aria-hidden="true"><path fill="currentColor" d="M8 0C3.58 0 0 3.58 0 8c0 3.54 2.29 6.53 5.47 7.59.4.07.55-.17.55-.38 0-.19-.01-.82-.01-1.49-2.01.37-2.53-.49-2.69-.94-.09-.23-.48-.94-.82-1.13-.28-.15-.68-.52-.01-.53.63-.01 1.08.58 1.23.82.72 1.21 1.87.87 2.33.66.07-.52.28-.87.51-1.07-1.78-.2-3.64-.89-3.64-3.95 0-.87.31-1.59.82-2.15-.08-.2-.36-1.02.08-2.12 0 0 .67-.21 2.2.82.64-.18 1.32-.27 2-.27s1.36.09 2 .27c1.53-1.04 2.2-.82 2.2-.82.44 1.1.16 1.92.08 2.12.51.56.82 1.27.82 2.15 0 3.07-1.87 3.75-3.65 3.95.29.25.54.73.54 1.48 0 1.07-.01 1.93-.01 2.2 0 .21.15.46.55.38A8.01 8.01 0 0 0 16 8c0-4.42-3.58-8-8-8Z"/></svg>`;
const STAR_ICON = `<svg viewBox="0 0 16 16" width="14" height="14" role="img" aria-label="stars"><path fill="currentColor" d="M8 .25a.75.75 0 0 1 .673.418l1.882 3.815 4.21.612a.75.75 0 0 1 .416 1.279l-3.046 2.97.719 4.192a.751.751 0 0 1-1.088.791L8 12.347l-3.766 1.98a.75.75 0 0 1-1.088-.79l.72-4.194L.818 6.374a.75.75 0 0 1 .416-1.28l4.21-.611L7.327.668A.75.75 0 0 1 8 .25Z"/></svg>`;

// The GitHub star count: refreshed by site.js, hidden until known.
function starFigure(before = "", after = "") {
  const n = META.stars === null ? "" : META.stars.toLocaleString("en-US");
  return `<span class="gh-stars" data-gh-stars${META.stars === null ? " hidden" : ""}>${before}${STAR_ICON} <span data-gh-stars-n>${n}</span>${after}</span>`;
}

// One plain sentence, which reads fine without the count.
function starCount() {
  return `If ZXC is useful to you, a <a href="${GH}">star on GitHub</a> helps others find it${starFigure(" (", " so far)")}.`;
}

function header(active) {
  const current = (href) => (active === href ? ' aria-current="page"' : "");
  const links = NAV.map((item) => (item
    ? `<li><a href="${item[0]}"${current(item[0])}>${item[1]}</a></li>`
    : '<li class="sep" aria-hidden="true"></li>')).join("");
  return `<a class="skip" href="#main">Skip to content</a>
<header class="masthead">
  <div class="inner">
    <p class="site-name"><a href="/"${current("/")}><img src="/assets/favicon.svg" width="28" height="28" alt="">ZXC</a></p>
    <nav class="navbar" id="menu" popover aria-label="Main"><ul>${links}</ul></nav>
    <a class="gh-link" href="${GH}">${GH_MARK}<span class="gh-name">GitHub</span>${starFigure()}</a>
    <button type="button" class="menu-btn" popovertarget="menu">Menu</button>
  </div>
</header>`;
}

function footer() {
  const today = new Date().toISOString().slice(0, 10);
  return `<footer class="footer">
  <div class="inner">
    <p><a href="#main">Back to top</a></p>
    <p><a href="${GH}/security/policy">Security policy</a></p>
    <p>Machine-readable: <a href="/llms.txt">llms.txt</a>, <a href="/benchmarks.json">benchmarks.json</a></p>
    <p>Copyright &copy; 2025 Bertrand Lebonnois and contributors.</p>
    <p>ZXC is free software, released under the BSD 3-Clause License. This site is generated from the <a href="${GH}">zxc repository</a>; please report problems with it on the <a href="${GH}/issues">issue tracker</a>.</p>
    <p>Updated: ${today} (ZXC ${esc(META.version)})</p>
  </div>
</footer>`;
}



function docBody(doc, { html, toc, title }, version) {
  const t = esc(title || doc.title);
  const meta = `<p class="doc-meta">ZXC ${esc(version)}. Generated from <a href="${GH}/blob/${BRANCH}/${doc.file}"><code>${esc(doc.file)}</code></a>; corrections are welcome as <a href="${GH}/edit/main/${doc.file}">pull requests</a>. ${starCount()}</p>`;
  const contents = doc.slug === "changelog" ? "" : contentsBlock(toc);
  const pagesNav = DOCS.map((d) => `<li><a href="/docs/${d.slug}/"${d === doc ? ' aria-current="page"' : ""}>${esc(d.title)}</a></li>`).join("");
  return `<div class="inner doc">
<aside class="side"><nav class="pages" aria-label="Documentation"><ul>${pagesNav}</ul></nav>${contents}</aside>
<article class="prose">
<h1>${t}</h1>
${meta}
${html}
<hr>
${nodeNav(doc)}
</article>
</div>`;
}

function layout({ title, description, urlPath, body, active, jsonLd }) {
  const canonical = SITE_URL + urlPath;
  const fullTitle = urlPath === "/" ? title : `${title} - ZXC`;
  return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>${esc(fullTitle)}</title>
<meta name="description" content="${esc(description)}">
<link rel="canonical" href="${canonical}">
<meta property="og:type" content="website">
<meta property="og:site_name" content="ZXC">
<meta property="og:title" content="${esc(fullTitle)}">
<meta property="og:description" content="${esc(description)}">
<meta property="og:url" content="${canonical}">
<meta property="og:image" content="${SITE_URL}/assets/og.png">
<meta property="og:image:width" content="1200">
<meta property="og:image:height" content="630">
<meta name="twitter:card" content="summary_large_image">
<link rel="icon" href="/favicon.ico" sizes="48x48">
<link rel="icon" href="/assets/favicon.svg" type="image/svg+xml">
<link rel="stylesheet" href="/assets/site.css?v=${ASSET_V.css}">
<script src="/assets/site.js?v=${ASSET_V.js}" defer></script>
${jsonLd ? `<script type="application/ld+json">${JSON.stringify(jsonLd)}</script>` : ""}
</head>
<body>
${header(active)}
<main id="main">
${body}
</main>
${footer()}
</body>
</html>
`;
}

// ---------------------------------------------------------------------------
// Landing page pieces generated from benchmarks.json
// ---------------------------------------------------------------------------
function benchLookup(cpu) {
  const m = new Map();
  for (const [name, comp, dec, ratio] of cpu.rows) m.set(name, { name, comp, dec, ratio });
  return m;
}

function gainHtml(z, r) {
  const x = z.dec / r.dec;
  let speed;
  if (x >= 1.02) speed = `<b>${x.toFixed(2)}&times; faster</b> decode`;
  else if (x > 0.98) speed = `<b>Decode within ${Math.max(1, Math.round(Math.abs(1 - x) * 100))}&#8239;%</b>`;
  else speed = `<b>${(1 / x).toFixed(2)}&times; slower</b> decode`;
  const size = z.ratio <= r.ratio ? "smaller output" : "larger output";
  return `${speed}, ${size} (${z.ratio.toFixed(2)}&#8239;% vs ${r.ratio.toFixed(2)}&#8239;%)`;
}

function renderFigure(bench) {
  const cpus = bench.cpus;
  const first = cpus[0];
  const perCpu = Object.fromEntries(cpus.map((c) => {
    const L = benchLookup(c);
    const max = Math.max(...bench.tiers.flatMap((t) => [L.get(t.zxc).dec, L.get(t.rival).dec]));
    return [c.id, { L, max }];
  }));

  const bar = (tier, which) => {
    const name = tier[which];
    const byCpu = {}, byCpuVal = {};
    for (const c of cpus) {
      const { L, max } = perCpu[c.id];
      const row = L.get(name);
      byCpu[c.id] = { w: +(row.dec / max).toFixed(4) };
      byCpuVal[c.id] = { html: `${fmt(row.dec)} MB/s` };
    }
    const f = byCpu[first.id], v = byCpuVal[first.id];
    // Rivals take their family's colour, as in the SVG charts.
    const family = name.startsWith("zstd") ? " zstd" : name.startsWith("lz4") ? " lz4" : "";
    return `<div class="bar ${which === "zxc" ? "zxc" : "rival" + family}">
          <div class="bar-label"><span class="codec">${esc(name)}</span><span class="val" data-by-cpu="${attrJson(byCpuVal)}">${v.html}</span></div>
          <div class="track"><div class="fill" style="--w:${f.w}" data-by-cpu="${attrJson(byCpu)}"></div></div>
        </div>`;
  };

  const tiers = bench.tiers.map((t) => {
    const gains = Object.fromEntries(cpus.map((c) => {
      const { L } = perCpu[c.id];
      return [c.id, { html: gainHtml(L.get(t.zxc), L.get(t.rival)) }];
    }));
    const r = perCpu[first.id].L.get(t.zxc).ratio;
    return `<div class="tier">
      <div class="tier-name">${esc(t.name)}<small>${r.toFixed(2)}&#8239;% of original</small></div>
      <div class="bars">
        ${bar(t, "zxc")}
        ${bar(t, "rival")}
        <div class="gain" data-by-cpu="${attrJson(gains)}">${gains[first.id].html}</div>
      </div>
    </div>`;
  }).join("\n");

  const radios = cpus.map((c, i) => `<label><input type="radio" name="cpu" value="${c.id}"${i === 0 ? " checked" : ""}> ${esc(c.label)}</label>`).join("\n        ");
  const details = Object.fromEntries(cpus.map((c) => [c.id, c.detail]));

  return `<figure class="bench" data-bench-figure>
    <p class="bench-title">Decompression speed against codecs of similar size</p>
    <fieldset>
      <legend>Processor:</legend>
        ${radios}
    </fieldset>
    ${tiers}
    <figcaption>Figure 1. Single-threaded decompression of <code>${esc(bench.corpus)}</code> (${(bench.corpusBytes / 1e6).toFixed(1)}&nbsp;MB), measured with ${esc(bench.tool)} and zxc ${esc(bench.zxcVersion)}. ZXC levels 1, 3, 6 and 7 are each compared with the codec that produces output of similar size. <span data-cpu-detail="${attrJson(details)}">${esc(first.detail)}</span>. Full results are in the <a href="#benchmarks">benchmark tables</a>.</figcaption>
  </figure>`;
}

/** Headline figures of the landing page, from the first processor's results. */
function renderHeroFacts(bench) {
  const cpu = bench.cpus[0];
  const L = benchLookup(cpu);
  const zxc = L.get("zxc -3"), lz4 = L.get("lz4");
  const facts = [
    [`${(zxc.dec / lz4.dec).toFixed(2)}&times;`, `the decompression speed of LZ4, at level 3 on ${esc(cpu.label)}`],
    [`${(zxc.dec / 1000).toFixed(0)} GB/s`, `decompressed on one thread, at level 3 on ${esc(cpu.label)}`],
    [`${zxc.ratio.toFixed(2)}&#8239;%`, `of the original size at level 3, against ${lz4.ratio.toFixed(2)}&#8239;% for LZ4`],
  ];
  return `<dl class="facts">${facts.map(([n, t]) => `<div><dt>${n}</dt><dd>${t}</dd></div>`).join("")}</dl>`;
}

function renderBenchTables(bench) {
  return bench.cpus.map((c, i) => {
    const rows = c.rows.map(([name, comp, dec, ratio]) => {
      const z = name.startsWith("zxc");
      return `<tr${z ? ' class="is-zxc"' : ""}><td class="codec">${esc(name)}</td><td class="num">${fmt(comp)}</td><td class="num">${fmt(dec)}</td><td class="num">${ratio.toFixed(2)}</td></tr>`;
    }).join("\n");
    return `<details${i === 0 ? " open" : ""}>
  <summary><strong>${esc(c.label)}</strong> (${esc(c.arch)})</summary>
  <p class="note">${esc(c.detail)}. Single thread, ${esc(bench.tool)}, <code>${esc(bench.corpus)}</code>. Speeds in MB/s; size as a percentage of the input.</p>
  <div class="table-scroll"><table>
    <thead><tr><th scope="col">Codec and level</th><th scope="col" class="num">Compression</th><th scope="col" class="num">Decompression</th><th scope="col" class="num">Size %</th></tr></thead>
    <tbody>${rows}</tbody>
  </table></div>
</details>`;
  }).join("\n");
}

const LEVEL_INFO = [
  [1, "Fastest", "Real-time assets, games, UI"],
  [2, "Fast", "Real-time assets, games, UI"],
  [3, "Default", "General use; smaller and faster to decode than LZ4"],
  [4, "Balanced", "General use, a little denser"],
  [5, "Compact", "Embedded and firmware"],
  [6, "Density", "Archives and read-mostly data; beats LZ4HC on both axes"],
  [7, "Ultra", "When size dominates; smaller than zstd -1, decodes 2.2&times; to 3.2&times; faster"],
];

function renderLevels(bench) {
  const L = benchLookup(bench.cpus[0]);
  const rows = LEVEL_INFO.map(([n, name, use]) => {
    const r = L.get(`zxc -${n}`);
    return `<tr${n === 3 ? ' class="is-zxc"' : ""}><td class="num">${n}</td><td>${name}</td><td>${use}</td><td class="num">${r ? r.ratio.toFixed(2) : ""}</td><td class="num">${r ? fmt(r.dec) : ""}</td><td class="num">${r ? fmt(r.comp) : ""}</td></tr>`;
  }).join("\n");
  return `<div class="table-scroll"><table>
    <thead><tr><th scope="col">Level</th><th scope="col">Name</th><th scope="col">Suited for</th><th scope="col" class="num">Size %</th><th scope="col" class="num">Decode MB/s</th><th scope="col" class="num">Encode MB/s</th></tr></thead>
    <tbody>${rows}</tbody>
  </table></div>`;
}

/** llms.txt: the whole documentation index and the first processor's results, as Markdown. */
function renderLlms(template, bench, entries, version, formatVersion) {
  const cpu = bench.cpus[0];
  const rows = cpu.rows.map(([name, comp, dec, ratio]) => `| ${name} | ${fmt(comp)} | ${fmt(dec)} | ${ratio.toFixed(2)} |`);
  const table = [
    `${bench.corpus} on ${cpu.detail}; ${bench.tool}, zxc ${bench.zxcVersion}, single thread. Other processors: [benchmarks.json](${SITE_URL}/benchmarks.json).`,
    "", "| Codec | Compression MB/s | Decompression MB/s | Size % |", "| --- | --- | --- | --- |", ...rows].join("\n");
  const docs = entries.map((d) => `- [${d.title}](${SITE_URL}${d.href}): ${d.blurb}`).join("\n");
  return template
    .replaceAll("{{VERSION}}", version)
    .replaceAll("{{FORMAT_VERSION}}", formatVersion)
    .replace("{{DOCS}}", () => docs)
    .replace("{{BENCH}}", () => table);
}

// ---------------------------------------------------------------------------
// Docs chrome
// ---------------------------------------------------------------------------
function nodeNav(doc) {
  const i = DOCS.indexOf(doc);
  const prev = DOCS[i - 1], next = DOCS[i + 1];
  const parts = [];
  if (next) parts.push(`Next: <a href="/docs/${next.slug}/" rel="next">${esc(next.title)}</a>`);
  if (prev) parts.push(`Previous: <a href="/docs/${prev.slug}/" rel="prev">${esc(prev.title)}</a>`);
  parts.push(`Up: <a href="/docs/" rel="up">Documentation</a>`);
  return `<div class="nodenav">${parts.join(", ")}</div>`;
}

function contentsBlock(toc) {
  if (toc.length < 3) return "";
  const items = [];
  for (const t of toc) {
    if (t.depth === 2) items.push({ ...t, kids: [] });
    else if (items.length) items[items.length - 1].kids.push(t);
  }
  const li = (t) => `<li><a href="#${esc(t.id)}">${esc(t.text)}</a>${t.kids && t.kids.length ? `<ul>${t.kids.map(li).join("")}</ul>` : ""}</li>`;
  return `<div class="contents" id="contents"><h2>On this page</h2><ul>${items.map(li).join("")}</ul></div>`;
}

// ---------------------------------------------------------------------------
// Doxygen reference
// ---------------------------------------------------------------------------
/** Runs Doxygen on docs/Doxyfile.in into OUT/docs/doxygen. Returns false if skipped. */
async function buildDoxygen(version) {
  const tpl = path.join(REPO, "docs/Doxyfile.in");
  if (!existsSync(tpl)) { console.warn("skip: docs/Doxyfile.in not found"); return false; }
  // The @VAR@ CMake would substitute, then the overrides for the site (last assignment wins).
  const conf = (await readFile(tpl, "utf8"))
    .replaceAll("@PROJECT_NAME@", "ZXC")
    .replaceAll("@PROJECT_VERSION@", version)
    .replaceAll("@PROJECT_DESCRIPTION@", "High-performance asymmetric lossless compression library") +
    `\nOUTPUT_DIRECTORY = "${path.join(OUT, "docs")}"\nHTML_OUTPUT = doxygen\nQUIET = YES\nWARNINGS = NO\nWARN_IF_INCOMPLETE_DOC = NO\nWARN_NO_PARAMDOC = NO\n`;
  const bin = process.env.DOXYGEN || "doxygen";
  const r = spawnSync(bin, ["-"], { cwd: REPO, input: conf, stdio: ["pipe", "inherit", "inherit"] });
  if (r.error) {
    // CI must publish the reference; a local preview can do without it.
    if (process.env.CI) throw new Error(`${bin} not found: ${r.error.message}`);
    console.warn(`skip: ${bin} not found, no Doxygen reference`);
    return false;
  }
  if (r.status !== 0) throw new Error(`${bin} exited with status ${r.status}`);
  return true;
}

// ---------------------------------------------------------------------------
// Build
// ---------------------------------------------------------------------------
// Star count at build time, so the footer reads right without JavaScript;
// site.js refreshes it in the browser. Optional: an offline or rate-limited build omits it.
async function githubStars() {
  try {
    const headers = { Accept: "application/vnd.github+json", "User-Agent": "libzxc.org-build" };
    if (process.env.GITHUB_TOKEN) headers.Authorization = `Bearer ${process.env.GITHUB_TOKEN}`;
    const res = await fetch("https://api.github.com/repos/hellobertrand/zxc", { headers, signal: AbortSignal.timeout(5000) });
    if (!res.ok) return null;
    const n = (await res.json()).stargazers_count;
    return Number.isInteger(n) ? n : null;
  } catch {
    return null;
  }
}

async function build() {
  const t0 = Date.now();
  if (!existsSync(path.join(REPO, "include/zxc_constants.h"))) {
    throw new Error(`No zxc checkout at ${REPO}. Set REPO_ROOT to a checkout of hellobertrand/zxc.`);
  }
  await rm(OUT, { recursive: true, force: true });
  await mkdir(OUT, { recursive: true });

  const constants = await readRepo("include/zxc_constants.h");
  const v = (k) => (constants.match(new RegExp(`#define\\s+ZXC_VERSION_${k}\\s+(\\d+)`)) || [])[1];
  const version = [v("MAJOR"), v("MINOR"), v("PATCH")].join(".");
  if (!/^\d+\.\d+\.\d+$/.test(version)) throw new Error("Could not read version from include/zxc_constants.h");
  const formatVersion = ((await readRepo("src/lib/zxc_internal.h")).match(/#define\s+ZXC_FILE_FORMAT_VERSION\s+(\d+)/) || [])[1];
  if (!formatVersion) throw new Error("Could not read ZXC_FILE_FORMAT_VERSION from src/lib/zxc_internal.h");
  const bench = JSON.parse(await readFile(path.join(SRC, "data/benchmarks.json"), "utf8"));
  const stars = await githubStars();
  META.stars = stars;
  const changelog = existsSync(path.join(REPO, CHANGELOG)) ? await readRepo(CHANGELOG) : "";
  // "[v0.15.0] - date" (CHANGELOG) or "## [0.14.1] - date" (CHANGELOG.md).
  const releaseDate = (changelog.match(new RegExp(`^(?:## )?\\[v?${reEscape(version)}\\] - (\\d{4}-\\d{2}-\\d{2})`, "m")) || [])[1] || "";
  META.version = version;
  META.releaseDate = releaseDate;

  const hash8 = async (f) => createHash("sha256").update(await readFile(path.join(SRC, f))).digest("hex").slice(0, 8);
  ASSET_V.css = await hash8("assets/site.css");
  ASSET_V.js = await hash8("assets/site.js");

  const pages = [];
  const write = async (urlPath, html) => {
    const file = urlPath.endsWith("/") ? path.join(OUT, urlPath, "index.html") : path.join(OUT, urlPath);
    await mkdir(path.dirname(file), { recursive: true });
    await writeFile(file, html);
    if (urlPath.endsWith("/")) pages.push(urlPath);
  };

  // Static assets
  await cp(path.join(SRC, "assets"), path.join(OUT, "assets"), { recursive: true });
  await cp(path.join(SRC, "_headers"), path.join(OUT, "_headers"));
  await cp(path.join(SRC, "assets/favicon.ico"), path.join(OUT, "favicon.ico"));
  if (existsSync(path.join(REPO, "docs/images"))) {
    await cp(path.join(REPO, "docs/images"), path.join(OUT, "docs/images"), { recursive: true });
  }
  // The landing page comes from this checkout, not REPO_ROOT (the release tag), so its
  // figures must too: a chart added after the release would otherwise be missing.
  const FIGURES = path.join(SITE, "..", "docs/images");
  if (!existsSync(FIGURES)) throw new Error(`Landing page figures not found in ${FIGURES}`);
  await cp(FIGURES, path.join(OUT, "assets/figures"), { recursive: true });

  // Landing page
  const landing = (await readFile(path.join(SRC, "index.html"), "utf8"))
    .replaceAll("{{VERSION}}", esc(version))
    .replaceAll("{{FORMAT_VERSION}}", esc(formatVersion))
    .replaceAll("{{BENCH_TOOL}}", esc(bench.tool))
    .replaceAll("{{RELEASE_DATE}}", releaseDate ? `, released on ${releaseDate}` : "")
    .replaceAll("{{STARS}}", () => starCount())
    .replace("{{HERO_FACTS}}", () => renderHeroFacts(bench))
    .replace("{{BENCH_FIGURE}}", () => renderFigure(bench))
    .replace("{{BENCH_TABLES}}", () => renderBenchTables(bench))
    .replace("{{LEVELS_TABLE}}", () => renderLevels(bench));
  await write("/", layout({
    title: "ZXC: Lossless compression library for ultra-fast decode",
    description: "ZXC is a lossless compression C library for write-once, read-many data. It decodes faster than LZ4 at a smaller size, with seekable archives, dictionaries and SIMD on ARM and x86.",
    urlPath: "/",
    body: highlightHtml(landing),
    active: "/",
    jsonLd: {
      "@context": "https://schema.org",
      "@type": "SoftwareSourceCode",
      name: "ZXC",
      alternateName: "libzxc",
      description: "High-performance lossless compression library built for ultra-fast decode.",
      codeRepository: GH,
      programmingLanguage: "C",
      license: "https://opensource.org/license/bsd-3-clause",
      version,
      author: { "@type": "Person", name: "Bertrand Lebonnois" },
      url: SITE_URL + "/",
    },
  }));

  // Documentation pages
  for (const doc of DOCS) {
    const abs = path.join(REPO, doc.file);
    if (!existsSync(abs)) { console.warn(`skip: ${doc.file} not found`); continue; }
    const { html, toc, title } = makeMarkdown(doc).render(await readFile(abs, "utf8"));
    const body = docBody(doc, { html, toc, title }, version);
    await write(`/docs/${doc.slug}/`, layout({
      title: doc.title,
      description: doc.blurb,
      urlPath: `/docs/${doc.slug}/`,
      body,
      active: NAV.some((item) => item?.[0] === `/docs/${doc.slug}/`) ? `/docs/${doc.slug}/` : "/docs/",
    }));
  }

  // Doxygen reference
  const entries = DOCS.map((d) => ({ ...d, href: `/docs/${d.slug}/` }));
  if (await buildDoxygen(version)) {
    entries.push(DOXYGEN);
    pages.push(DOXYGEN.href);
  }

  // Docs index, by group
  const groups = [...new Set(entries.map((d) => d.group))];
  const lists = groups.map((g) => `<h2>${esc(g)}</h2>
<dl class="doclist">
${entries.filter((d) => d.group === g).map((d) => `  <div><dt><a href="${d.href}"${d.newTab ? ' target="_blank" rel="noopener"' : ""}>${esc(d.title)}</a></dt>\n  <dd>${esc(d.blurb)}</dd></div>`).join("\n")}
</dl>`).join("\n");
  await write("/docs/", layout({
    title: "Documentation",
    description: "ZXC documentation: whitepaper, examples, API reference, CLI manual and wire format specification.",
    urlPath: "/docs/",
    active: "/docs/",
    body: `<div class="inner">
<h1>ZXC documentation</h1>
<p>This documentation describes ZXC ${esc(version)}. It is generated from the <code>docs/</code> directory of the source repository, so it always matches the released code. If you are new to ZXC, start with the <a href="/#start">quick start</a> and then the <a href="/docs/examples/">examples</a>.</p>
<p class="doc-meta">${starCount()}</p>
${lists}
</div>`,
  }));

  // 404
  const nf = layout({
    title: "Page not found",
    description: "This page does not exist.",
    urlPath: "/404.html",
    active: "",
    body: `<div class="inner"><h1>Page not found</h1><p>There is no page at this address. It may be mistyped, or the page may have moved.</p><p>Try the <a href="/">home page</a> or the <a href="/docs/">documentation</a>.</p></div>`,
  });
  await writeFile(path.join(OUT, "404.html"), nf.replace('<meta name="description"', '<meta name="robots" content="noindex">\n<meta name="description"'));

  // SEO + hosting files
  const today = new Date().toISOString().slice(0, 10);
  await writeFile(path.join(OUT, "sitemap.xml"),
    `<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n` +
    pages.map((p) => `  <url><loc>${SITE_URL}${p}</loc><lastmod>${today}</lastmod></url>`).join("\n") +
    `\n</urlset>\n`);
  await writeFile(path.join(OUT, "llms.txt"),
    renderLlms(await readFile(path.join(SRC, "llms.txt"), "utf8"), bench, entries, version, formatVersion));
  const { _comment, ...benchData } = bench;
  await writeFile(path.join(OUT, "benchmarks.json"), JSON.stringify(benchData, null, 2) + "\n");
  await writeFile(path.join(OUT, "robots.txt"), `User-agent: *\nAllow: /\n\nSitemap: ${SITE_URL}/sitemap.xml\n`);

  console.log(`built ${pages.length} pages for ZXC ${version} (format v${formatVersion}) in ${Date.now() - t0} ms -> ${path.relative(process.cwd(), OUT) || "."}`);
}

// ---------------------------------------------------------------------------
// Local preview server (no dependency)
// ---------------------------------------------------------------------------
const TYPES = { ".html": "text/html; charset=utf-8", ".css": "text/css", ".js": "text/javascript", ".svg": "image/svg+xml",
  ".png": "image/png", ".woff2": "font/woff2", ".json": "application/json", ".xml": "application/xml", ".txt": "text/plain; charset=utf-8", ".ico": "image/x-icon" };

function serve(port = Number(process.env.PORT) || 8080) {
  createServer(async (req, res) => {
    try {
      let p = decodeURIComponent(new URL(req.url, "http://x").pathname);
      let file = path.join(OUT, p);
      if (file !== OUT && !file.startsWith(OUT + path.sep)) throw new Error("bad path");
      if (existsSync(file) && (await stat(file)).isDirectory()) file = path.join(file, "index.html");
      if (!existsSync(file)) { res.writeHead(404, { "content-type": TYPES[".html"] }); res.end(await readFile(path.join(OUT, "404.html"))); return; }
      res.writeHead(200, { "content-type": TYPES[path.extname(file)] || "application/octet-stream" });
      res.end(await readFile(file));
    } catch { res.writeHead(400); res.end(); }
  }).listen(port, "127.0.0.1", () => console.log(`preview on http://localhost:${port}`));
}

await build();
if (process.argv.includes("--serve")) serve();
