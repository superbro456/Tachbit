# Changes

## 0.11.0
- Smarter completion that guesses what fits where:
  - inside `Player(`: the fields you have not written yet, and «все поля» fills them all at once
    (a variable with the same name and type goes in by itself, the rest get `0`, `0.0`, `""`, `false`);
  - after `hp:`, after `p.hp =`, inside `f(a, ` and `list.add(`: values of the right type first —
    your variables, their fields (`g.player.money`), functions that give this type, a new obj with all fields, enum values;
  - after `.` on long chains: `g.round.enemies[0].`, `held(p).`, `maps.rows_of(1)`; list methods `add pop clear`, dict methods;
  - `each x in ` offers lists (also fields like `g.walls`), `if ` puts yes/no values first, `use ` lists modules;
  - line starters inside functions (`each … in` with your last list, `count`, `if`, `repeat while`) and at the top of a file.
- Completion opens by itself after `(`, `,`, `:`, `=` and a space where it can help.
## 0.10.0
- Language helper: completion while typing (your variables, functions, obj fields after `.`,
  `ui.` functions from `use` modules, built-in words), hover with signature and description,
  go to definition (F12, also into `lib/*.tb`), parameter hints inside `f(`, file outline,
  all references (Shift+F12) and rename (F2).
- Descriptions for all 220 built-in words.
- If `.tb` files were set to open as another language (for example Python), the extension offers to fix it.
- The same helper as a standalone LSP server for other editors: `tb-lsp` (`lsp/server.js`).

## 0.9.7
- Icon: the Tachbit logo tile.

## 0.9.6
- New icon: the Tachbit file icon.

## 0.9.5
- Errors are underlined in English too (`tb lang en`).

## 0.9.4
- The green Run/Debug button, F5 and the Touch Bar run the `.tb` file.
- Marketplace page: README, license, links.

## 0.9.0
- Colors, Tachbit Dark/Light themes, run on F5 and ▶, errors in the code, snippets.
