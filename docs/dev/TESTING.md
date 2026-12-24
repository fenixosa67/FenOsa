# Сборка, проверка, упаковка

Команды выполняются в корне проекта. «Проверено» значит, что шаг действительно выполнялся 22–24 декабря 2026.

| Платформа | Сборка | Проверка | Упаковка |
|:--|:--|:--|:--|
| Windows x64, LLVM-MinGW | проверено | проверено | — |
| Windows x64, MSVC | не проверено | не проверено | не проверено |
| Windows arm64 | только ядро, без NaiveProxy | не проверено | не проверено |
| macOS arm64, x86_64 | проверено с Windows, без NaiveProxy; на самом Mac не собиралось | не проверено | состав `.app` проверен, на Mac она не запускалась |
| Linux x86_64, arm64 | только ядро, без NaiveProxy | не проверено | не проверено |

## Что нужно

- CMake ≥ 3.20, Ninja, компилятор с C++20
- Qt 6 с модулями Widgets, Network, Svg, Test и LinguistTools (проверено на 6.12.1)
- Go версии из `core/go.mod`, `protoc`, `protoc-gen-go`, `protoc-gen-go-grpc`
- Python 3 для сценариев

## Сборка

Интерфейс:

```bash
mkdir -p build && cp script/srslist.h build/
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<путь к Qt>
cmake --build build --target FenOsa
```

`script/srslist.h` — список готовых наборов правил. Свежий: <https://raw.githubusercontent.com/throneproj/routeprofiles/rule-set/srslist.h>.

Ядро (папка `DEST` очищается, поэтому у ядра она своя):

```bash
GOOS=windows GOARCH=amd64 DEST=$PWD/build/core bash script/build_go.sh
```

| Платформа | `GOOS` / `GOARCH` | Особенности |
|:--|:--|:--|
| Windows x64 / arm64 | `windows` / `amd64`, `arm64` | `libcronet.dll` из `DEST` кладётся рядом с ядром |
| macOS | `darwin` / `arm64`, `amd64` | всё сразу делает `bash script/build_macos_local.sh`, результат в `../mac-build`. На Intel он сам скачивает Qt и Go с поддержкой macOS 11 |
| Linux | `linux` / `amd64`, `arm64` | всё сразу делает `make`, затем `sudo make install` |

Рядом с программой должны лежать `FenOsaCore` и библиотеки Qt (`windeployqt`, `macdeployqt`).

## Модульные тесты

Ядро и интернет не нужны.

```bash
cmake -S tests -B build/tests -G Ninja -DCMAKE_PREFIX_PATH=<путь к Qt>
cmake --build build/tests
ctest --test-dir build/tests --output-on-failure
```

| Тест | О чём |
|:--|:--|
| `tst_schedule` | планировщик: интервалы, перевод часов назад |
| `tst_startup` | разбор командной строки, передача ссылок между копиями, выбор языка |
| `tst_quit` | полный выход при открытых диалогах |
| `tst_compat` | старые ссылки и имена |
| `tst_base`, `tst_logger`, `tst_shared` | вспомогательный код, журнал, страны и уведомления |
| `tst_validation` | проверка введённых значений |
| `tst_database`, `tst_repos`, `tst_folder` | база, перенос старых баз, папка данных |
| `tst_subscriptions` | обновление подписок и сохранение личных списков |
| `tst_http`, `tst_channel`, `tst_connection` | загрузка, связь с ядром, подключение |
| `tst_otp` | одноразовые коды |

Все тесты слушают только `127.0.0.1` и `[::1]`, поэтому брандмауэр о них не спрашивает.

## Тесты ядра

Лежат рядом с кодом в `core`. Файлы `core/gen/*.pb.go` к этому времени должны быть созданы сборкой ядра.

```bash
cd core
go vet ./...
go test -tags "with_clash_api,with_quic,with_wireguard,with_utls,with_dhcp,with_tailscale,with_openvpn,with_openconnect,with_ikev2,badlinkname,tfogo_checklinkname0" -ldflags=-checklinkname=0 ./...
```

Тесты слушают только `127.0.0.1`, `[::1]` и локальные каналы, не меняют DNS, брандмауэр и права и не просят прав администратора.

## Сценарии на настоящей программе

`tests/ui/checks.py` запускает собранную программу без видимого окна, нажимает кнопки и смотрит на результат. Для этого в папку `generic` рядом с программой кладётся модуль `fenosadriver` из `build/tests`. В выпуск он не входит.

```bash
mkdir -p build/generic && cp build/tests/*fenosadriver* build/generic/
python tests/ui/checks.py build/FenOsa.exe --jobs 3        # все
python tests/ui/checks.py build/FenOsa.exe routes latency  # выбранные
```

У каждого сценария свои папка данных и локальные серверы. Системный прокси и Tun не включаются: если настройка окажется другой, сценарий останавливается. `--shots <папка>` сохраняет снимки окна.

| Сценарий | О чём |
|:--|:--|
| `options`, `migration`, `auto_update` | настройки проверок, перенос старых значений, автообновление |
| `animations` | переключатель анимаций и скрытое окно |
| `connection`, `adblock`, `early_test`, `core_crash` | подключение, недоступный список рекламы, проверка сразу после запуска, падение ядра |
| `quit_main`, `quit_connected`, `quit_dialog`, `quit_page` | полный выход |
| `config` | просмотр конфигурации |
| `routes` | исключения двух серверов одной подписки: маршруты, DNS, трафик |
| `old_names`, `device_id` | ссылки и маршруты с прежним именем, идентификатор устройства |
| `second_copy` | ссылки и файлы, открытые вторым запуском |
| `headless` | запуск без окна: состояние, одна копия на папку, остановка |
| `lists`, `latency` | большие списки, «Самый быстрый» |
| `sections` | все страницы и окна настроек в двух темах и двух размерах, сохранение DNS, порта и кода |

## Витрина окна

Рисует окно на придуманных данных, без ядра и сети: удобно смотреть внешний вид.

```bash
cmake -S script/fenosa-preview -B build/preview -G Ninja -DCMAKE_PREFIX_PATH=<путь к Qt>
cmake --build build/preview --target preview
build/preview/preview <папка для снимков>
```

## Другие проверки

`tests/ui/compare_configs.py <прежняя программа> <новая программа>` запускает обе на одинаковых данных и сравнивает созданные конфигурации sing-box и Xray построчно.

Не запускайте программу для проверок без `-appdata <папка>`: она откроет обычную папку данных пользователя.

```bash
python script/check_translations.py --lupdate <путь к lupdate>    # переводы совпадают с кодом
python script/inherited_share.py <исходники Throne 1.4.7>         # сколько строк ещё унаследовано
```

Граница между движком и окнами проверяется при каждой сборке (`cmake/EngineBoundary.cmake`).

## Проверить руками

На своём компьютере, со своей подпиской:

1. «Системный прокси»: подключиться, открыть сайт, выйти по Ctrl+Q / Cmd+Q. Прокси в настройках системы должен вернуться к прежнему.
2. «Все приложения»: то же самое; после выхода интернет работает.
3. Выключить компьютер при активном подключении, после включения проверить интернет.
4. Трей: скрыть окно, вернуть, выйти через меню.
5. Щёлкнуть по ссылке `fenosa://` в браузере, когда программа закрыта и когда уже запущена.
6. Windows: выдать ядру права для режима «Все приложения», затем отозвать их в «Диагностике».
7. Обновить копию с настоящими данными: подписки, списки и настройки на месте. Сначала сделать резервную копию папки `config`.

## Выпуск

1. Добавьте раздел новой версии в `CHANGELOG.md`.
2. Пробная сборка без публикации: «Actions» → «FenOsa Release» → «Run workflow».
3. Отправьте тег вида `v0.2.2`. Процесс `.github/workflows/release.yml` соберёт четыре архива (Windows x64, macOS для Apple и для Intel, Linux x64) и опубликует их вместе, когда все сборки будут готовы. Обычный push в `main` ничего не выпускает.

Имена архивов менять нельзя: по ним программа находит своё обновление (`src/ui/fenosa/Updates.cpp`).

## Упаковка

Эти сценарии рассчитаны на сборку на GitHub (`.github/workflows/build.yml.disabled`, выключена) и в этот раз не запускались.

Для Mac есть отдельная сборка на GitHub без чужих репозиториев: `.github/workflows/macos.yml`. Она запускается только вручную («Actions» → «Сборка для Mac» → «Run workflow»), собирает программу для Apple silicon и Intel тем же `script/build_macos_local.sh` и хранит архивы 14 дней. Ещё ни разу не запускалась.

| Что | Чем |
|:--|:--|
| Windows, архив и установщик | `script/deploy_windows.sh`, `script/pack_release.sh windows <версия>`, `script/windows_installer.iss` (Inno Setup) |
| macOS, `.app` | `script/deploy_macos.sh`, `script/pack_release.sh macos <версия>` |
| Linux: zip, deb, rpm | `script/deploy_linux64.sh`, `script/pack_release.sh linux-amd64 <версия>` (или `linux-arm64`), внутри `pack_debian.sh` и `pack_rpm.sh` |

- Программа для macOS подписана только локально (`codesign --sign -`), без сертификата Apple. На чужом Mac её придётся один раз разрешить: «Системные настройки» → «Конфиденциальность и безопасность» → «Всё равно открыть».
- Сценарий установщика переписан, но ещё не собирался. Проверить руками: установку в обычную и в свою папку, обновление поверх, удаление с сохранением данных и без него, тихое удаление (`/SILENT` должен сохранить данные).
- Параметры для сборок дистрибутивов: `-DFENOSA_CORE_IN_PATH=1` (ядро ищется в `PATH`), `-DFENOSA_ELEVATION_HINT="…"` (что посоветовать, если права ядру выдать нельзя), `-DFENOSA_DESKTOP_EXEC="…"` (команда для автозапуска и ссылок).
- Файлы для Windows не подписаны, поэтому возможно предупреждение SmartScreen.
- Сборка на GitHub берёт Qt, Go и OpenSSL из репозиториев `throneproj`. До включения их надо заменить своими, см. [REWRITE_PLAN.md](REWRITE_PLAN.md).
