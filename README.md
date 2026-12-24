# FenOsa

<img src="res/public/FenOsa.png" width="96" alt="FenOsa">

Настольный прокси-клиент для Windows, macOS и Linux: Qt 6, C++20, внутри ядра [sing-box](https://github.com/SagerNet/sing-box) и [Xray-core](https://github.com/XTLS/Xray-core).

- **Одно окно.** Вкладки «Подключение», «Приложения», «Сайты» и «Настройки»; второго, «расширенного» окна нет.
- **Два способа подключения.** «Системный прокси» и «Все приложения» (Tun).
- **Подписки** обновляются сами, по умолчанию раз в 5 минут; интервал и расписание можно менять для каждой.
- **«Самый быстрый»** измеряет ответ через сами серверы (HTTP GET, не ICMP) по всей подписке. Если проверку отменить или никто не ответил, текущее подключение остаётся.
- **Свои списки** приложений и сайтов: «Напрямую», «Через VPN» и «Блокировка». Они хранятся отдельно и переживают обновление подписки.
- **В «Настройках»**: защита от утечки DNS и обрыва, DNS, резервные копии, одноразовые пароли, управление по HTTP, диагностика.
- **Без окна**: на сервере программа работает как служба, `FenOsa --headless`.

## Сборка

Нужны CMake ≥ 3.20, Ninja, компилятор с C++20, Qt 6 (Widgets, Network, Svg, LinguistTools), Go версии из `core/go.mod` и `protoc`.

```bash
# интерфейс
curl -fLo build/srslist.h --create-dirs https://raw.githubusercontent.com/throneproj/routeprofiles/rule-set/srslist.h
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<путь к Qt>
cmake --build build --target FenOsa

# ядро: GOOS/GOARCH нужной платформы; кладёт FenOsaCore в DEST
GOOS=windows GOARCH=amd64 DEST=$PWD/build/core bash script/build_go.sh
```

`FenOsaCore` должен лежать рядом с программой. На Linux то же самое делает `make`, затем `sudo make install`. Подробности по платформам и упаковке, а также команды тестов — в [TESTING.md](TESTING.md).

## Документы

| Файл | О чём |
|:--|:--|
| [AUDIT.md](AUDIT.md) | что проверено, какие ошибки найдены и как исправлены |
| [REWRITE_PLAN.md](REWRITE_PLAN.md) | план переписывания на собственный код |
| [REWRITE_STATUS.md](REWRITE_STATUS.md) | что уже переписано, что ещё унаследовано |
| [TESTING.md](TESTING.md) | как собрать, проверить и упаковать |

## Происхождение и лицензия

FenOsa распространяется по лицензии [GPL-3.0](LICENSE): программу можно передавать и менять, но вместе с исходным кодом и на тех же условиях. Гарантий нет.

Проект начался с кода [Throne](https://github.com/throneproj/Throne) 1.4.7 (GPL-3.0). Все его части написаны заново, но около 16 % строк по-прежнему совпадают, и новый код писался с оглядкой на прежний. Поэтому авторы Throne сохраняют свои права, а лицензия остаётся той же. Подробности — в [REWRITE_STATUS.md](REWRITE_STATUS.md). FenOsa не связан с командой Throne и ею не поддерживается.

### Чужой код в составе программы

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
