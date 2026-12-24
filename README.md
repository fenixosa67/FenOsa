# FenOsa

<img src="res/public/FenOsa.png" width="96" alt="FenOsa">

## Скачать FenOsa

[![Скачать для Windows x64](https://img.shields.io/badge/Скачать-Windows_x64-0969da?style=for-the-badge)](https://github.com/fenixosa67/FenOsa/releases/latest/download/FenOsa-windows-amd64.zip)
[![Скачать для macOS Apple Silicon](https://img.shields.io/badge/Скачать-macOS_Apple_Silicon-24292f?style=for-the-badge)](https://github.com/fenixosa67/FenOsa/releases/latest/download/FenOsa-macos-arm64.zip)
[![Скачать для Linux x64](https://img.shields.io/badge/Скачать-Linux_x64-157347?style=for-the-badge)](https://github.com/fenixosa67/FenOsa/releases/latest/download/FenOsa-linux-amd64.zip)

[Все версии и контрольные суммы](https://github.com/fenixosa67/FenOsa/releases) · [Авторство и условия использования](NOTICE.md)

Распакуйте архив целиком. На Windows запустите `FenOsa.exe`, на Linux — `FenOsa`. На Mac с Apple Silicon и macOS 14.4 или новее перенесите FenOsa.app в «Программы». Сборки без сертификата издателя. Для работы TUN после обновления может понадобиться повторное подтверждение прав.

![FenOsa проверяет задержку на демонстрационной подписке](res/public/preview.png)

## Возможности

Настольный прокси-клиент для Windows, macOS и Linux: Qt 6, C++20, внутри ядра [sing-box](https://github.com/SagerNet/sing-box) и [Xray-core](https://github.com/XTLS/Xray-core).

- **Одно окно.** В разделах «Через VPN» и «Без VPN» переключайтесь между приложениями и сайтами. Если личные правила совпали, действует «Без VPN».
- **Два способа подключения.** «Системный прокси» и «Все приложения» (Tun).
- **Подписки** обновляются сами, по умолчанию раз в 5 минут; интервал и расписание можно менять для каждой.
- **«Самый быстрый»** измеряет ответ через сами серверы (HTTP GET, не ICMP) по всей подписке. Если проверку отменить или никто не ответил, текущее подключение остаётся.
- **Свои списки** приложений и сайтов: «Напрямую», «Через VPN» и «Блокировка». Они хранятся отдельно и переживают обновление подписки.
- **В «Настройках»**: защита от утечки DNS и обрыва, DNS, резервные копии, одноразовые пароли, управление по HTTP, диагностика.
- **Без окна**: на сервере программа работает как служба, `FenOsa --headless`.

### Как настроить маршруты

1. Чтобы направить весь трафик через сервер, откройте «Через VPN» и выберите «Всё». В «Без VPN» добавьте исключения.
2. Чтобы использовать сервер только для отдельных сайтов и программ, выберите «Через VPN» → «Только выбранное» и заполните списки.
3. Для перехвата трафика программ, которые игнорируют настройки системного прокси, включите «Все приложения» на экране подключения.

Если профиль «Авто» провайдера не отвечает как обычная ссылка, включите импорт правил подписки и обновите её. Для совпадающих по имени профилей FenOsa использует доступную полную конфигурацию Xray с выбором по задержке. Кнопка «Самый быстрый» работает независимо от функции провайдера.

## Обновления

При открытом окне FenOsa проверяет стабильные выпуски на GitHub при запуске и затем раз в шесть часов. Нажмите «Обновить», чтобы загрузить архив для своей системы, сверить SHA-256 и перезапустить приложение. «Позже» отложит предложение до следующего запуска. Нужна запись в папку установки, на Linux также нужна утилита `unzip`. Проверка отключена при запуске с `-appdata`.

Для выпуска отправьте тег вида `v0.2.1` на GitHub. Процесс FenOsa Release соберёт три архива и опубликует их вместе, когда все сборки будут готовы. Обычный push в main не вызывает обновление.

## Сборка

Нужны CMake ≥ 3.20, Ninja, компилятор с C++20, Qt 6 (Widgets, Network, Svg, LinguistTools), Go версии из `core/go.mod` и `protoc`.

```bash
# интерфейс
mkdir -p build && cp script/srslist.h build/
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
