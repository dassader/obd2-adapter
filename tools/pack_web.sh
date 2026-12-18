#!/usr/bin/env bash
set -euo pipefail

tools="$(dirname "$2")/web-tools"
npm install --prefix "$tools" --prefer-offline --ignore-scripts --no-audit --no-fund \
    --no-save --no-package-lock html-minifier-terser@7.2.0

NODE_PATH="$tools/node_modules" node - "$1" "$2" "$3" <<'JS'
const { readFileSync, writeFileSync } = require('node:fs');
const { minify } = require('html-minifier-terser');
const { gzipSync } = require('node:zlib');

async function pack(input, output, settings) {
    const url = new URL(settings);
    if (!['http:', 'https:'].includes(url.protocol) || url.username || url.password)
        throw Error('Invalid SETTINGS_URL');
    const source = readFileSync(input, 'utf8').replace('"__SETTINGS_URL__"', () => JSON.stringify(url.href));
    const html = await minify(source, {
        collapseWhitespace: true,
        collapseBooleanAttributes: true,
        removeComments: true,
        removeAttributeQuotes: true,
        removeRedundantAttributes: true,
        removeOptionalTags: true,
        minifyCSS: true,
        minifyJS: { toplevel: true, compress: { passes: 3 } },
    });
    // The minifier can silently pass through invalid inline JavaScript.
    const script = html.match(/<script>([\s\S]+?)<\/script>/);
    if (!script) throw Error('Missing iframe bootstrap');
    new (require('node:vm').Script)(script[1]);
    const pack = gzipSync(html, { level: 9 });
    writeFileSync(output, pack);
    console.log(`${input}: ${pack.length} gzip bytes`);
}

pack(process.argv[2], process.argv[3], process.argv[4]).catch(error => {
    console.error(error);
    process.exitCode = 1;
});
JS
