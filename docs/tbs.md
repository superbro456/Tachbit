# Файлы .tbs — разметка и стили окна

В файле `.tbs` написано, **что** стоит в окне и **как выглядит**, а **что делает** программа — в `.tb`.
Читает `.tbs` библиотека `lib/view.tb` (`use view`), рисует `lib/ui.tb`. Сам язык для этого не менялся.

Вещь пишется как `obj`: вид, имя и место в скобках. Ниже, с отступом, идут свойства «ключ: значение».

```
btn save (A1:B2)
    text: Сохранить
    color: white
    backcolor: #3ad6c1
    corner.radius: 12
    corner.color: accent
```

## Где стоит вещь — в скобках

| Скобки | Что |
|---|---|
| `(B2)`, `(A1:C2)` | клетки сетки, как в Excel: столбцы `A B C ...` (до `Z`), строки `1 2 3 ...` |
| `(40, 120)` | точки от левого и верхнего края; размер — по содержимому |
| `(40, 120, 200, 36)` | точки и размер: x, y, ширина, высота |
| `(-20, -20)` | минус — от правого и нижнего края (кнопка в углу остаётся в углу, когда окно тянут) |
| `(50%, 10, 40%, 36)` | проценты — доля окна |
| `()` или без скобок | вещь сама встаёт в следующую свободную клетку: слева направо, сверху вниз |

## Сетка экрана

```
screen main 4x7          // экран main: 4 столбца, 7 строк
    cols: 200 * * 120    // ширина столбцов: число точек или * (делят остаток поровну); не написали — все *
    rows: 56 40 * * 52   // высота строк так же
    space: roomy         // расстояния: tight, normal (так по умолчанию), roomy
```

Если нужно точно: `gap: 12` (между клетками) и `pad: 20` (от края окна).

**Окно растягивают.** Клетки `*` растут и сжимаются вместе с окном, а места по точкам считаются заново в каждом кадре.
Если окно стало меньше, чем точные размеры `cols` и `rows` вместе, они сжимаются в одну долю, и за край ничего не уходит.
Длинный текст в узкой клетке кончается на «..». Вещь, которой совсем негде встать, просто не рисуется.

### Размеры столбцов и строк

| Запись | Что |
|---|---|
| `200` или `200px` | ровно 200 точек |
| `*` | делит остаток поровну с другими `*` |
| `200+` | как `*`, но не уже 200 точек (в CSS это `minmax(200px, 1fr)`) |
| `auto` (в `rows`) | высота по самой высокой вещи в строке (в CSS `auto`) |
| `cols: fill 170` | столько столбцов по 170 точек, сколько влезает; вещи сами текут по порядку (в CSS `repeat(auto-fill, ...)`) |

### Узкое окно — режим «как на телефоне»

Если окно уже 560 точек, сетка сама становится одним столбцом: вещи идут сверху вниз по порядку,
карточка — на всю ширину со своими вещами внутри, а колесо мыши листает (справа видна тонкая полоска).

| Свойство | Где | Что |
|---|---|---|
| `narrow: 700` | у экрана | с какой ширины окно считается узким (по умолчанию 560) |
| `narrow: off` | у экрана | никогда не перестраивать |
| `narrow: hide` | у вещи | в узком окне вещь прячется |
| `narrow: only` | у вещи | вещь видна только в узком окне |
| `order: 2` | у вещи | место в узком окне (меньше — выше); не написали — как в файле |
| `span: all` | у вещи | в потоке занимает всю ширину (заголовки, `area`, `line` и так всю) |

## Вещи

| Вид | Что | Свои свойства |
|---|---|---|
| `title` | крупный заголовок | `text` |
| `heading` | заголовок раздела | `text` |
| `subtitle` | подзаголовок | `text` |
| `text` | обычный текст | `text` |
| `note` | бледная пометка | `text` |
| `caps` | маленькая подпись ЗАГЛАВНЫМИ над полем | `text` |
| `code` | код моноширинным шрифтом | `text` |
| `chip` | цветная метка | `text` |
| `btn имя` | кнопка | `text`, `look: main / second / soft / ghost / danger` |
| `link имя` | текст-ссылка | `text` |
| `icon имя` | круглая кнопка-значок | `text: ×` |
| `field имя` | поле ввода | `hint` (подсказка), `value` (что написано сначала) |
| `area имя` | многострочное поле | `value` |
| `switch имя` | переключатель-«пилюля» | `text`, `on: yes` |
| `check имя` | галочка | `text`, `on: yes` |
| `slider имя` | ползунок | `min`, `max`, `value` |
| `pick имя` | выбор из списка | `items: Один \| Два \| Три`, `value: 1` (выбран второй) |
| `tabs имя` | вкладки | `items`, `value` |
| `card` | карточка-фон: вещи в её клетках отходят от краёв | `padding`, `spot` |
| `progress` | кольцо или полоска прогресса | `value: 64`, `look: ring` (так по умолчанию) или `bar`, `thick: 10` (толщина), `track` (цвет дорожки), `accent` (цвет заполнения), `text` (в середине кольца; `none` — без надписи) |
| `avatar` | круглый аватар | `text` (буквы берутся из слов: «Айгерим Нурланова» → «АН»), `src` (картинка), `ring: accent` (кольцо вокруг), `status: online / away / busy / offline` (точка), `badge: camera` (значок в белом кружке) |
| `line` | черта | |
| `box` | пустая коробка, как div: фон, рамка и вещи внутри (см. «Коробки внутри коробок») | `flow`, `gap`, `justify`, `align.items` |
| `image` | картинка | `src` (`.png`, `.jpg`, `.webp`, `.svg` — svg рисуется гладко под размер места), `fit` |
| `tree` | дерево (иерархия сцены, папки) | `items: Сцена \| > [folder #5b8cff] Остров \| >> [cube] Дом` — `>` в начале = уровень вложенности, `[вид цвет]` — значок (folder, cube, scene, light, camera, file или имя из `icon`) и его цвет; `value` — выбранная строка, `accent`. Стрелка или двойной щелчок сворачивает ветку, колесо мыши прокручивает. Выбор: `view.number_of(v, id)` |

Имя нужно вещам, на которые нажимают или в которые пишут: по нему программа узнаёт нажатие и текст.

## Общие свойства (как в CSS)

Можно писать наши имена или имена из CSS: справа — то же самое по-CSS-ному. Размеры — в точках (`12` или `12px`), в процентах, или как в CSS: `1.5em` и `2rem` (по 16 точек), `10vh` и `50vw` (доля высоты и ширины окна).

| Свойство | CSS | Что |
|---|---|---|
| `text` | текст тега | надпись |
| `color` | `color` | цвет текста |
| `backcolor` | `background`, `background-color` | цвет фона |
| `corner.radius` | `border-radius` | скругление краёв |
| `corner.color` | `border-color` | цвет рамки |
| `corner.width` | `border-width` | толщина рамки (0 — без рамки) |
| `width`, `height` | `width`, `height` | своя ширина и высота (точки или % места) |
| `min.width`, `max.width`, `min.height`, `max.height` | `min-width` ... | не меньше и не больше |
| `scale` | `transform: scale` | вся вещь крупнее или мельче: `1.5` или `150%` |
| `margin` | `margin` | отступ снаружи: `8` или `8 16` (сверху-снизу, слева-справа) |
| `padding` | `padding` | отступ внутри (текст от краёв; у `card` — вещи от краёв карточки) |
| `size` | `font-size` | размер букв |
| `font` | `font-weight`, `font-family` | `regular`, `bold`, `rounded` (круглый, Nunito), `heavy` (самый жирный круглый, Nunito ExtraBold), `script` (рукописный, Great Vibes), `system` (шрифт Mac — SF), `serif` (с засечками), `mono` (код), `display` (заголовки), шрифт системы по имени (`Georgia`, `Arial`), файл `fonts/My.ttf`, список `Georgia, serif` — берётся первый, что нашёлся |
| `align` | `text-align` | `left`, `center`, `right` |
| `spacing` | `letter-spacing` | разрядка между буквами |
| `line.height` | `line-height` | высота строки: `1.5` или `150%` |
| `transform` | `text-transform` | `upper`, `lower`, `capitalize` |
| `decoration` | `text-decoration` | `underline`, `line-through` |
| `wrap` | `white-space` | `yes` — длинный текст переносится по словам (абзац) |
| `opacity` | `opacity` | прозрачность: `0.5` или `50%` |
| `shadow` | `box-shadow` | тень: `none`, `small`, `medium`, `big` — или как в CSS: `0 8 24 rgba(0, 0, 0, 0.2)` (сдвиг вправо, сдвиг вниз, размытие, [разлив], цвет); несколько теней через запятую |
| `corner.style` | `border-style` | у `card`: `dashed` — рамка пунктиром, `dotted` — точками (толщина — `corner.width`) |
| `corner.style: line` | `border-bottom` | у `field`, `pick`: только линия снизу; у `tabs`: подчёркивание вместо таблетки |
| `visible` | `display: none`, `visibility: hidden` | `no` — вещь спрятана |
| `layer` | `z-index` | слой: больше — выше |
| `overflow` | `overflow` | у `card`: вещи внутри обрезаны её скруглёнными краями (так по умолчанию); `visible` — не обрезать |
| `cursor` | `cursor` | курсор над вещью: `hand`, `text`, `move` |
| `tip` | `title` | подсказка, если задержать мышь |
| `disabled` | `disabled` | `yes` — кнопку не нажать (серая) |
| `hover.color`, `hover.backcolor`, `hover.corner.color` ... | `:hover { ... }` | любое свойство с `hover.` — когда мышь над вещью |
| `active.backcolor` ... | `:active { ... }` | пока на вещь нажимают мышью |
| `focus.corner.color`, `focus.backcolor` ... | `:focus { ... }` | у `field` и `area`, пока в них печатают |
| `below.700.size` ... | `@media (max-width: 700px)` | любое свойство с `below.N.` — пока место экрана уже N точек; границ сколько угодно, из подходящих берётся самая узкая |
| `animate` | `animation` | появление: `fade-in`, `slide-up`, `slide-down`, `slide-left`, `slide-right`; `pulse` — мягко «дышит» всё время. Вещи внутри `card` появляются вместе с ней |
| `animate.time`, `animate.delay` | `animation-duration`, `animation-delay` | сколько длится и сколько ждать перед началом: `400`, `400ms`, `0.4s` |
| `look` | — | вид кнопки: `main`, `second`, `soft`, `ghost`, `danger` |
| `accent` | `accent-color` | цветное у поля, ползунка, переключателя |
| `style` | `class` | взять свойства из стиля |
| `icon` | — | нарисованный значок перед надписью (у `btn`, `chip`, `text`, заголовков; у `icon` — вместо надписи): `arrow back up down play pause edit check close plus minus star fire camera exit user bell book clock calendar heart search home chat lock gear mic video menu dot` |
| `icon.color` | — | свой цвет значка |
| `arrow` | — | `yes` — у кнопки справа стрелка в тёмном кружке (как «Продолжить →») |
| `shape` | `border-radius: 50%` | `pill` — круглые концы, `circle` — круг, `square` — острые углы |
| `spot` | `radial-gradient` | у `card`: мягкое пятно света внутри карточки, цвет `rgba(...)`; `spot.at: top right` (ещё `top left`, `bottom right`, `bottom left`, `center`) |

Цвета: имена темы — `accent ink dim red panel bg raised field line faint white black` (они сами меняются в светлой теме),
имена из CSS — `green blue yellow orange purple pink gray transparent`, и `#ff8800`, `#f80`, `rgb(255, 136, 0)`.

Картинка: `image (A1:B3)` и `src: cat.png` (путь от программы или от папки файла .tbs). Вписывается в место целиком;
`fit: fill` — растянуть на всё место.

## Стекло — вид по умолчанию

Каждый экран .tbs сам рисуется стеклом: на фоне картинка (`lib/back/glass.jpg`), карточки полупрозрачные
и размывают то, что под ними, поля и кнопки тоже полупрозрачные. Свой фон — `backimage` или `backcolor` у экрана.

| У экрана | Что |
|---|---|
| `theme: solid` | обычный сплошной тёмный вид, без стекла |
| `theme: glass` | стекло (так по умолчанию) |

Значения по умолчанию (как на экране `glass` в примере). Что напишешь сам — важнее:

| Вещь | По умолчанию |
|---|---|
| фон экрана | `lib/back/glass.jpg`, `backdim: 15%` |
| `card` | `backcolor: rgba(255, 255, 255, 0.12)`, `corner.color: rgba(255, 255, 255, 0.35)`, `corner.radius: 22`, `blur: 18`, `padding: 24`, без тени |
| `btn` с `look: main` | `backcolor: gradient(to right, #3ad6c1, #6b5bff)`, `glow: #6b5bff`, белый текст |
| другие `btn` | полупрозрачные, `transition: 200` |
| `field`, `area` | тёмное стекло, `corner.color: rgba(255, 255, 255, 0.3)` |
| `title`, `heading` | `text.shadow: yes` |
В программе без .tbs стекло включает `ui.glass(u)`, а картинку фона даёт `ui.glass_image(u)`.

**Своё стекло для всего файла.** Стиль с именем вида меняет все такие вещи сразу, без `style:` у каждой:

```
style card
    backcolor: rgba(255, 255, 255, 0.2)
    blur: 30
    corner.radius: 16

style btn
    glow: none
```

## Фон, стекло и прочая красота

| Свойство | CSS | Где | Что |
|---|---|---|---|
| `backimage: sky.jpg` | `background-image: url(sky.jpg)` | экран, `card`, любая вещь | картинка на фоне |
| `backfit: cover` | `background-size` | там же | `cover` — заполнить всё, лишнее обрезано краями (у экрана и `card` так по умолчанию), `contain` — вписать целиком, `fill` — растянуть, `center` — как есть |
| `backblur: 12` | `filter: blur(12px)` | экран | размыть фон-картинку |
| `backdim: 30%` | — | экран, `card` | затемнить фон (текст поверх читается лучше) |
| `blur: 18` | `backdrop-filter: blur(18px)` | любая вещь | размыть то, что под вещью: матовое стекло |
| `backcolor: rgba(255, 255, 255, 0.12)` | так же | любая вещь | полупрозрачный цвет; ещё `#ffffff20` и `transparent` |
| `backcolor: gradient(#3ad6c1, #6b5bff)` | `linear-gradient(...)` | экран, `card`, `btn` | градиент сверху вниз; `gradient(to right, a, b, c)` — слева направо, `to bottom right` (`135deg`) и другие углы — по диагонали, цветов сколько угодно |
| `glow: accent` | `box-shadow: 0 0 18px цвет` | любая вещь | цветное свечение вокруг |
| `text.shadow: yes` | `text-shadow` | текст | тень у букв (`yes` — тёмная, или свой цвет) |
| `transition: 200` | `transition` | любая вещь | `hover.*` цвета меняются плавно, а не сразу |
| `motion: spring 400 32` / `motion: smooth 70` / `motion: none` | — | любая вещь | как двигается наведение и нажатие: пружина (жёсткость, затухание; затухание 2·√жёсткости — без перелёта, меньше — чуть пружинит) или остывание (τ в мс: до цели остаётся e^(−t/τ)). Одинаково на 30, 60 и 120 Гц. Без `motion` `transition: N` = остывание с τ = N/3 |
| `knob: square` / `line` / `none` | — | `switch`, `slider` | вид ручки: квадратная, палочка, без ручки (у ползунка) |
| `mark: dot` / `cross` / `fill` | — | `check` | вид галочки: точка, крестик, сплошная заливка |
| `thick: 6` | — | `switch`, `slider` | толщина дорожки |
| `knob.size: 26` / `knob.color: #fff3c4` | — | `switch`, `slider` | свой размер и цвет бегунка (больше дорожки — выступает за неё, как в Material) |
| `track: rgba(255, 255, 255, 0.12)` | — | `switch`, `slider`, `progress` | цвет пустой дорожки |
| `mark.color: #00ffd5` | — | `check` | цвет галочки (или точки) |
| `flat: yes` | — | `btn`, `switch`, `check`, `slider`, `tabs`, `progress` | ровные заливки: без перелива и блика (по умолчанию у всех форм объём — светлее сверху, темнее снизу, блик внутри) |
| `shine: yes` | — | `btn`, `card` | у кнопки — блик внутри сверху (объёмная капсула), у карточки — световая кромка сверху |
| `look: pills` / `look: outline` | — | `tabs` | вкладки отдельными таблетками / рамка, которая едет к выбранной (без `look` — плашка, `corner.style: line` — черта) |
| `corner.width: 2` | `border-width` | `btn`, `icon`, `chip`, `field` | контур вместо заливки |
| `opacity: 60%` | `opacity` | любая вещь | теперь настоящая прозрачность: сквозь вещь видно картинку |

Свойства фона экрана пишутся сразу под `screen`, как `cols` и `rows`:

```
screen glass 3x4
    backimage: sky.jpg
    backdim: 15%
    card login (A2:B4)
        backcolor: rgba(255, 255, 255, 0.12)
        corner.color: rgba(255, 255, 255, 0.35)
        blur: 18
    btn go (A4:B4)
        text: Войти
        backcolor: gradient(to right, #3ad6c1, #6b5bff)
        glow: #6b5bff
```

Весь пример — экран `glass` в `examples/apps/tbs_demo/app.tbs` (`TBS_PAGE=glass tb run examples/apps/tbs_demo/main.tb`).

### Как на сайте: тени, пунктир, состояния, анимации

```
style plan from card
    corner.radius: 1.25em
    shadow: 0 10 30 rgba(15, 23, 42, 0.16), 0 2 6 rgba(15, 23, 42, 0.08)
    animate: slide-up
    animate.time: 0.5s

screen site 3x4
    title (A1:C1)
        size: 2em
        below.700.size: 1.4em
    plan p2 (B2:B3)
        animate.delay: 120ms
        corner.style: dashed
    field mail (A4:B4)
        focus.corner.color: #4f46e5
    btn send (C4)
        active.backcolor: #3730a3
        animate: pulse
```

Весь пример — `examples/apps/site_look/site.tbs`. Выделения обычного текста мышью пока нет.

## Коробки внутри коробок (как div в div)

Что написано под вещью с отступом **как вещь** (`вид имя`), лежит **внутри** неё. Так из маленьких
кирпичей собирается любой блок: строка списка, карточка товара, шапка сайта. Самый простой кирпич —
`box` (пустая коробка, как `div`): у неё нет своего рисунка, только фон, рамка и то, что внутри.

```
box top (A1)
    flow: row
    justify: between
    align.items: center
    padding: 10 18
    text name
        text: Tachbit
    box links
        flow: row
        gap: 26
        link l1
            text: Цены
        link l2
            text: Книги
    btn hi
        text: Войти
```

Внутри коробки место в скобках не нужно: вещи раскладываются сами. Свойства раскладки (у той, что внутри лежит
другие, — у «родителя»):

| Свойство | Что | CSS |
|---|---|---|
| `flow` | `column` — сверху вниз (по умолчанию), `row` — в ряд, `wrap` — в ряд с переносом, `grid` — сеткой, `stack` — друг на друге | `display: flex`, `flex-direction`, `flex-wrap`, `display: grid` |
| `gap` | расстояние между вещами | `gap`, `column-gap`, `row-gap` |
| `justify` | вдоль ряда: `start`, `center`, `end`, `between`, `around`, `evenly` | `justify-content` |
| `align.items` | поперёк: `stretch` (по умолчанию), `start`, `center`, `end` | `align-items` |
| `padding` | отступ внутри | `padding` |
| `overflow` | `hidden` / `clip` — обрезать по краю, `scroll` / `auto` — прокрутка колесом, `visible` — не обрезать | `overflow` |
| `cols` | для `flow: grid`: число столбцов (`3`), размеры (`200 1* 2*`) или `fill 240` — сколько влезет по 240 | `grid-template-columns` (`repeat()`, `fr`, `minmax`, `auto-fill`) |
| `rows` | для `flow: grid`: высоты строк (`auto`, `120`, `1*`) | `grid-template-rows` |

Свойства у вещи внутри коробки:

| Свойство | Что | CSS |
|---|---|---|
| `grow` | забрать свободное место (`1`, `2` — вдвое больше) | `flex-grow`, `flex: 1` |
| `shrink` | уступать место, когда тесно (`0` — не сжиматься) | `flex-shrink` |
| `basis` | начальный размер в ряду | `flex-basis` |
| `align.self` | своё положение поперёк | `align-self` |
| `span`, `span.rows` | в сетке: занять столбцов / строк | `grid-column: span 2` |
| `order` | порядок | `order` |
| `width`, `height` | свой размер; без них — по тому, что внутри | `width`, `height` |
| `left`, `top`, `right`, `bottom` или место в скобках `(x, y, ш, в)` | стоит в точке внутри родителя, не в ряду | `position: absolute` + `top/left/...` |

Нажатие на коробку с именем ловится как на кнопку: `view.pressed(v, "имя")`. Внутри коробки вещь можно найти по
имени через точку, если коробка — готовый вид (см. ниже): `view.pressed(v, "buy.go")`.

## Свои виды и библиотеки: kind и use

Чтобы не собирать одно и то же с нуля, коробку описываешь один раз как **вид** и потом ставишь по имени,
как `btn` или `card` (как компонент на сайте). `{имя}` внутри вида подставляется из свойств вещи, которую поставили;
чего не написали — берётся значение по умолчанию из самого вида.

```
kind stat
    flow: column
    padding: 18 20
    corner.radius: 18
    label: Подпись          // значения по умолчанию
    value: 0
    caps label
        text: {label}
    text value
        text: {value}
        size: 30

screen main 3x1
    stat sales (A1)
        label: Выручка
        value: 128 400
        backcolor: #1d2340   // свои свойства поверх вида тоже можно
```

`kind имя from другой` — вид на основе другого вида. Вещи, написанные внутри поставленного вида, добавляются после его
собственных.

**Библиотека** — это обычный файл `.tbs` с видами. `use basic.tbs` наверху своего файла берёт все его виды и стили.
Файл ищется рядом с твоим `.tbs`, потом в `TB_LIB/tbs` и в `~/.tachbit/lib/tbs` (туда кладёт установщик).
Готовая библиотека `lib/tbs/basic.tbs`: `badge` (метка с точкой), `stat` (плитка с числом), `row` (строка списка с
аватаром), `price` (карточка тарифа с галочками), `glowbtn` (кнопка со свечением), `toast` (всплывающее сообщение).
Поделиться своими видами — просто отдать свой `.tbs` файл.

## Всё как в CSS: рамки, слои, маски, смешивание, фильтры

Эти свойства работают у любой вещи, не только у `box`.

| Свойство | Что | CSS |
|---|---|---|
| `corner.top`, `corner.right`, `corner.bottom`, `corner.left` | рамка только с одной стороны: `2 #6b5bff`, `1 dashed rgba(255,255,255,.3)` | `border-top` ... |
| `corner.line` | рамка целиком одной строкой: `1 solid #fff` | `border` |
| `backcolor: a, b, c` | фон из слоёв через запятую, первый — сверху: `gradient(...)`, `radial(цвет at top left)`, `url(файл.jpg)`, цвет | несколько `background` |
| `mask` | маска: `gradient(to bottom, white, transparent)`, `circle`, `pill`, `round`, `box` или картинка `.png` | `mask-image` |
| `mask.fit` | как растянуть картинку-маску | `mask-size` |
| `blend` | как смешать с тем, что под вещью: `multiply`, `screen`, `overlay`, `darken`, `lighten`, `color-dodge`, `color-burn`, `hard-light`, `soft-light`, `difference`, `exclusion`, `add` | `mix-blend-mode` |
| `filter` | `brightness(1.2) contrast(1.1) saturate(0) grayscale(1) sepia(1) invert(1) opacity(.5) hue(90deg)` — можно несколько | `filter` |
| `blur` | размытие того, что под вещью | `backdrop-filter: blur()` |
| `color: gradient(...)` | текст, залитый градиентом | `background-clip: text` |
| `spacing` | расстояние между буквами (`2`, `0.1em`) | `letter-spacing` |
| `before`, `after` | вещь до и после содержимого (вложенная `before` / `after` с `top`, `right` ...) | `::before`, `::after` |
| `inset` | все четыре края сразу для вещи в точке | `inset` |

`blend` смешивает с тем, что нарисовано **внутри того же родителя** (как `isolation: isolate` в CSS). В своём коде то же
делают слова ядра `group_begin_in`, `group_mask`, `group_blend`, `group_filter` (см. guide.md).

Пример всего этого — `examples/apps/boxes` (`cd examples/apps/boxes && tb run main.tb site`, экраны `site`, `kinds`, `fx`).

## Обрезка: картинки и карточки со скруглёнными углами

Всё, что лежит внутри `card` (в её клетках или в точках внутри неё), обрезано её краями вместе со скруглением, как `overflow: hidden` в CSS: обложка во всю ширину, свечение кнопки, свет `spot`, фото на фоне `backimage` не вылезают за углы. Не нужно — `overflow: visible` у карточки.

У `image`: `corner.radius: 16` — скруглённые углы самой картинки, `shape: circle` — круглое фото, `fit: cover` — заполнить место, лишнее обрезано. У `avatar` с `src` фото само круглое.

```
card course (120, 124, 330, 400)
    backcolor: white
    corner.radius: 28
image (120, 124, 330, 180)
    src: cover.jpg
    fit: cover            // верхние углы срезает карточка
image (144, 434, 56, 56)
    src: teacher.jpg
    fit: cover
    corner.radius: 16
```

Пример — экран «Мои курсы» в `examples/apps/lms_look/cabinet.tbs`. В своём коде то же самое делают слова ядра `clip_rect` и `clip_round` (см. guide.md).

## Кнопки любой высоты

Кнопка и поле по умолчанию высотой 36 точек. Если у вещи есть `height`, размер в скобках `(x, y, ш, в)` или крупный `size`,
кнопка берёт всю высоту: `height: 58` — высокая строка списка, `shape: pill` — таблетка, `shape: circle` — круглая.

Пример целого экрана в таком виде — кабинет ученика `examples/apps/lms_look/cabinet.tbs`
(`tb run examples/apps/lms_look/main.tb`): аватар с кольцом, кнопки-таблетки со стрелкой, кольца прогресса,
плитки разной формы, свет в тёмной карточке, рукописные заголовки.

## Стили

Это как классы в CSS: стиль пишется один раз, а вещь берёт его через `style:`. Её собственные свойства важнее свойств стиля.

```
style price
    color: accent
    size: 22
    align: right

screen main 2x2
    text total (B2)
        text: Итого: 0 сом
        style: price
```

### Взять у другой вещи: from

`from: имя` — вещь берёт все свойства у другой вещи (с любого экрана), а ты пишешь только то, что меняешь:

```
card a (A1)
    backcolor: gradient(#ff6ea0, #6b5bff)
    corner.radius: 26
card b (B1)
    from: a
    corner.radius: 6        // всё как у a, только углы другие
```

Стиль тоже можно сделать из другого стиля: `style tile_blue from tile`.

### Свой вид вещи — как obj в .tb

Родителя пишешь один раз, а потом ставишь его как обычную вещь и сверху меняешь, что нужно:

```
style pill from btn                 // pill — это кнопка с такими свойствами
    backcolor: gradient(to right, #3ad6c1, #6b5bff)
    corner.radius: 18
    glow: #6b5bff

screen main 3x2
    pill save (A1)
        text: Сохранить
    pill send (B1)
        text: Отправить
        backcolor: gradient(to right, #ff6ea0, #ffa06e)   // своё поверх родителя
```

Стиль-родитель пиши в файле выше экранов, где он стоит.

### Откуда вещь берёт свойство

Без каскада CSS и без `!important`: свойство берётся из первого места, где оно написано.

1. Свойства под самой вещью.
2. Вещь из `from:` (и её `from:`, если есть).
3. Родитель (`pill save` берёт из `style pill`) или стиль из `style:` (и стиль, из которого он сделан: `style a from b`).
4. Стиль с именем вида: `style card`, `style btn`.
5. Стекло по умолчанию.

Вещь внутри карточки ничего не берёт у карточки сама: если нужно — `from:` или `style:`.

## Логика в .tb

```
use ui
use view

func main()
    window_sharp()
    try window_open(820, 520, "Окно из .tbs")
    u = ui.start()
    v = view.file("app.tbs")
    repeat while window_alive()
        ui.frame(u)
        clear_window(u.bg)
        view.screen(u, v, "main")
        if view.pressed(v, "save")
            print(view.text_of(v, "name"))
        ui.end_frame(u)
```

| Слово | Что |
|---|---|
| `view.file("app.tbs")` | прочитать файл (`view.from_text(текст)` — из готового текста) |
| `view.screen(u, v, "main")` | нарисовать экран (экранов в файле может быть несколько) |
| `view.pressed(v, "save")` | кнопку нажали в этом кадре |
| `view.text_of(v, "name")` / `view.put_text(v, "name", "...")` | текст поля |
| `view.is_on(v, "id")` / `view.put_on(v, "id", true)` | переключатель, галочка |
| `view.number_of(v, "id")` / `view.put_number(v, "id", 5)` | ползунок, номер в списке, вкладка |

Поменяли `.tbs` и сохранили — окно перерисуется само (файл перечитывается каждые 30 кадров), а то, что ввели в поля, остаётся.
Ошибку в `.tbs` окно покажет красным, с номером строки, а программа не падает.

Пример: `examples/apps/tbs_demo` (`tb run examples/apps/tbs_demo/main.tb`).

## Редактор интерфейса (мышкой)

```
tb run examples/apps/ui_editor/main.tb меню.tbs
```

Открывает файл `.tbs` (нет файла — создаст новый) и показывает экран так, как его нарисует программа.
Слева — что добавить (кнопка, текст, поле, ползунок …) и список вещей экрана, справа — свойства выделенной вещи.

- щёлкни вещь — выделится; **тяни** — едет по клеткам (вещь в точках — по точкам, в том же виде: −20 остаётся от правого края);
- тяни **уголок справа внизу** — размер (клетки `A1:C2` или ширина и высота);
- справа меняешь имя, место, текст, цвета, скругление, шрифт … — экран меняется сразу;
- Delete — удалить, Cmd+D — копия, Cmd+Z / Cmd+Shift+Z — отменить и вернуть, Cmd+S — сохранить;
- «▶ Проверить» — экран работает как в программе: кнопки жмутся, поля пишутся;
- «+ экран» — новый экран, «Сетка» — показать клетки.

Сохраняет в тот же `.tbs`: меняются только строки тех вещей, которые правил, комментарии и порядок остаются.
Код программы трогать не нужно. Если программа запущена, она подхватит сохранённый файл сама.
Пример меню поверх 3D: `examples/apps/ui_editor/menu_over_3d.tb` и `shooter_menu.tbs`.
