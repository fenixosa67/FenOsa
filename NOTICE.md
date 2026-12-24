# FenOsa

© 2026 fenixosa67 — автор изменений FenOsa. Права на исходные компоненты сохраняются за их авторами, включая разработчиков [Throne](https://github.com/throneproj/Throne).

Исходный код распространяется по [GNU GPL версии 3](LICENSE). При распространении сохраняйте уведомления об авторских правах и лицензии. Указывайте, какие изменения вы внесли и когда. Предоставляйте соответствующие исходники получателям сборок на условиях GPL.

Лицензия на код не предоставляет прав на обозначение и логотип FenOsa в качестве товарных знаков. Не выдавайте изменённые или сторонние сборки за официальные и не заявляйте об одобрении со стороны автора без его согласия.

Официальные версии выходят на [странице релизов fenixosa67/FenOsa](https://github.com/fenixosa67/FenOsa/releases).

## Происхождение

Проект начался с кода [Throne](https://github.com/throneproj/Throne) 1.4.7 (GPL-3.0). Программа переписана, но часть строк по-прежнему совпадает с исходными, поэтому авторы Throne сохраняют свои права, а лицензия остаётся той же. FenOsa не связана с командой Throne и ею не поддерживается.

## Чужой код в составе программы

| Что | Лицензия |
|:--|:--|
| [sing-box](https://github.com/SagerNet/sing-box), сейчас в сборке [throneproj](https://github.com/throneproj) | GPL-3.0 или новее |
| [Xray-core](https://github.com/XTLS/Xray-core), там же | MPL-2.0 |
| [Qt](https://www.qt.io/) | LGPL-3.0 |
| WireGuard для Windows: `core/internal/winipcfg`, `core/internal/guard/wfp_windows.go` | MIT, © WireGuard LLC |
| [SQLiteCpp](https://github.com/SRombauts/SQLiteCpp) и [SQLite](https://www.sqlite.org/) | MIT; общественное достояние |
| [simple-protobuf](https://github.com/tonda-kriz/simple-protobuf), [fkYAML](https://github.com/fktn-k/fkYAML) | MIT |
| [quirc](https://github.com/dlbeer/quirc) | ISC |
| [Monocypher](https://monocypher.org/) | CC0 или BSD-2-Clause |
| `3rdparty/WinCommander` из UpdateNode Client, © UpdateNode UG | Apache-2.0 или GPL-3.0 |
| Шрифты эмодзи: [Twemoji](https://github.com/mozilla/twemoji-colr), [Noto Color Emoji](https://github.com/googlefonts/noto-emoji) | CC BY 4.0 (рисунки) и Apache-2.0; OFL 1.1 |

Остальные библиотеки ядра перечислены в `core/go.mod`. Тексты лицензий и имена авторов стоят в самих файлах и рядом с ними.
