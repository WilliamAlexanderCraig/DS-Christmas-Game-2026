# Browser player — third-party software

This folder is an **unmodified build** of
[pilas-melonDS](https://github.com/josepilas/pilas-melonds), the
HTML5/WebAssembly frontend for [melonDS](https://melonds.kuribo64.net/)
(copyright the melonDS team, GPL-3.0).

It is vendored here so the playtest page can preload `../christmas.nds`
same-origin and run without any server-side code. Only one file was added:
`autoload.js`, which fetches the ROM and hands it to the player's file input
exactly as a user would. `index.html` differs from upstream by a single
`<script src="./autoload.js">` tag.

Sources of the corresponding code:

* pilas-melonDS — <https://github.com/josepilas/pilas-melonds>
* melonDS — <https://github.com/melonDS-emu/melonDS>
* prebuilt files mirrored from <https://josepilas.github.io/pilas-melonds/>

Licence: GPL-3.0. See the upstream repositories for the full text and the
source needed to rebuild these files.
