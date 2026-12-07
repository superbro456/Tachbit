#!/bin/bash
# Ставит команду tb, чтобы запускать Tachbit из любой папки:
#   ./tools/install.sh        — поставить компилятор (он написан на самом Tachbit)
# После этого:  tb new имя  /  tb start имя
# Запускай этот скрипт заново после git pull, чтобы tb обновился.
cd "$(dirname "$0")/.." || exit 1
bin="$HOME/.tachbit/bin"
mkdir -p "$bin" || exit 1
# семя compiler/seed/tb.c собирает компилятор из compiler/*.tb
# TB_PREBUILT=1 — build/tb уже скачан готовым (tools/get.sh), собирать не нужно
if [ -n "$TB_PREBUILT" ] && [ -x ./build/tb ]; then
    echo "компилятор готовый, из Releases"
else
    ./tools/build_tb.sh || exit 1
fi
cp ./build/tb "$bin/tb"
echo "стоит компилятор на Tachbit"
# общие библиотеки (use ui): lib/*.tb → ~/.tachbit/lib
mkdir -p "$HOME/.tachbit/lib/fonts" "$HOME/.tachbit/lib/back" "$HOME/.tachbit/lib/tbs" && cp lib/*.tb "$HOME/.tachbit/lib/" && cp lib/fonts/* "$HOME/.tachbit/lib/fonts/" && cp lib/back/* "$HOME/.tachbit/lib/back/" && cp lib/tbs/* "$HOME/.tachbit/lib/tbs/" && echo "библиотеки: $HOME/.tachbit/lib"

# помощник языка для редакторов (LSP): ~/.tachbit/lsp и команда tb-lsp (нужен node)
mkdir -p "$HOME/.tachbit/lsp" && cp tools/vscode/lsp/*.js tools/vscode/lsp/*.json "$HOME/.tachbit/lsp/"
printf '#!/bin/sh\nexec node "$HOME/.tachbit/lsp/server.js" "$@"\n' > "$bin/tb-lsp" && chmod +x "$bin/tb-lsp"

# язык сообщений: если ещё не выбран — по языку системы (поменять: tb lang en / tb lang ru)
if [ ! -f "$HOME/.tachbit/lang" ]; then
    lang=en
    if [ "$(uname -s)" = "Darwin" ]; then
        defaults read -g AppleLanguages 2>/dev/null | grep -q '"*ru' && lang=ru
    fi
    case "${LC_ALL:-${LC_MESSAGES:-$LANG}}" in ru*) lang=ru ;; esac
    echo "$lang" > "$HOME/.tachbit/lang"
fi

line='export PATH="$HOME/.tachbit/bin:$PATH"'
added=""
for rc in "$HOME/.zshrc" "$HOME/.bashrc"; do
    if [ -f "$rc" ] || [ "$rc" = "$HOME/.zshrc" ]; then
        if ! grep -qs '.tachbit/bin' "$rc"; then
            printf '\n# Tachbit\n%s\n' "$line" >> "$rc"
            added="yes"
        fi
    fi
done

echo "готово: tb стоит в $bin"
"$bin/tb" version
if [ -n "$added" ]; then
    echo "закрой и открой терминал заново (или выполни: source ~/.zshrc), и команда tb заработает везде"
fi
