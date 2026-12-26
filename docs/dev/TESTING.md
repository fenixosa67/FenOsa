# Сборка, проверка, упаковка

Команды выполняются в корне проекта. «Проверено» значит, что шаг действительно выполнялся 22–24 декабря 2026.

| Платформа | Сборка | Проверка | Упаковка |
|:--|:--|:--|:--|
| Windows x64, LLVM-MinGW | проверено | проверено | — |
| Windows x64, MSVC | не проверено | не проверено | не проверено |
| Windows arm64 | только ядро, без NaiveProxy | не проверено | не проверено |
| macOS arm64, x86_64 | проверено с Windows, без NaiveProxy; на самом Mac не собиралось | не проверено | состав `.app` проверен, на Mac она не запускалась |
| Linux x86_64, arm64 | только ядро, без NaiveProxy | не проверено | не проверено |
| Android 5.0 и новее | проверено на GitHub | проверено на эмуляторах | проверено на GitHub |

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

Рядом с программой должны лежать `FenoCore`, библиотеки Qt (`windeployqt`, `macdeployqt`) и папка `rule-sets`: готовые наборы правил, `geoip.dat` и `geosite.dat`. Её собирает `bash script/fetch_rulesets.sh build/rule-sets build/srslist.h`. На Mac она лежит в `Feno.app/Contents/Resources`.

Новые файлы, которые идут с программой, кладите в эту же папку. Установленная Feno обновляется по списку имён из `res/fenosa/update.ps1` и `update.sh` своей версии, поэтому файл с новым именем рядом с программой до неё не дойдёт.

## Права после обновления

Для режима «Все приложения» ядру нужны права администратора, и они привязаны к его файлу. Чтобы после обновления их не выдавали заново, прежнее ядро передаёт их новому командой `FenoCore --renew`, но только если рядом лежит `FenoCore.signed`: список файлов ядра с суммами, подписанный ключом выпусков. Список пишет `script/sign_core.sh`, проверяет `core/internal/renewal`. Ключ тот же, что у Android; без него сборка работает, но права после обновления на неё спросят снова.

Переменная `FENOSA_RELEASES` задаёт вместо GitHub другой адрес выпусков: по `<адрес>/latest/download/SHA256SUMS` должна быть переадресация на `<адрес>/download/v<версия>/SHA256SUMS`, рядом лежат сами архивы. Подпись ядра она не отменяет.

## Android

Движок — пакет `core/mobile`, приложение — папка `android` (Kotlin, без сторонних библиотек). Нужны JDK 17 или новее, Android SDK и NDK 28 или 29.

```bash
ANDROID_HOME=<путь к SDK> bash script/build_android.sh 1.2.3
```

Получаются `Feno-android.apk` для любого телефона и по одному файлу для `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86`. С `KEEP_CORE=1` уже собранный движок не собирается заново.

Android обновляет приложение, только если новая версия подписана тем же ключом. Ключ передаётся переменными `FENO_KEY_FILE` и `FENO_KEY_PASSWORD`, имя записи в нём — `feno`; на GitHub это секреты `FENO_ANDROID_KEY` (файл в base64) и `FENO_ANDROID_KEY_PASSWORD`. Без них сборка подписывается отладочным ключом и для выпуска не годится.

`tests/android/checks.py` пользуется приложением на эмуляторе, как человек: добавляет подписку, подключается, меняет списки. Компьютер при этом играет провайдера и сервер VPN и записывает всё, что через него прошло, а два пробных приложения открывают сайты. Запрос, на который пришёл ответ и которого нет в записи, прошёл мимо VPN.

```bash
(cd android && ./gradlew :probe:assembleDebug)
python tests/android/checks.py --apk Feno-android-x86_64.apk --probes android/probe/build/outputs/apk --shots shots
```

С `--sing-box` и `--xray` (файлы программ для этого компьютера) проверяются и настоящие протоколы: Reality, Trojan, Hysteria 2, TUIC, Shadowsocks, VMess, XHTTP.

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
| `tst_shortcut` | ярлык Windows |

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
python tests/ui/checks.py build/Feno.exe --jobs 3        # все
python tests/ui/checks.py build/Feno.exe routes latency  # выбранные
```

На Mac проверяется готовая `Feno.app`. В ней есть только обычная оконная система, поэтому окна видны на экране:

```bash
mkdir -p plugins/generic && cp build/tests/*fenosadriver* plugins/generic/
FENOSA_PLATFORM=cocoa QT_PLUGIN_PATH=$PWD/plugins python3 tests/ui/checks.py ../mac-build/Feno.app/Contents/MacOS/Feno
```

Сценарии идут по одному, и другие окна в это время лучше не трогать: клавиши получает только активное окно.

У каждого сценария свои папка данных и локальные серверы. Системный прокси и Tun не включаются: если настройка окажется другой, сценарий останавливается. `--shots <папка>` сохраняет снимки окна.

| Сценарий | О чём |
|:--|:--|
| `options`, `migration`, `auto_update` | настройки проверок, перенос старых значений, автообновление |
| `animations` | переключатель анимаций и скрытое окно |
| `connection`, `adblock`, `early_test`, `core_crash` | подключение и переподключение, недоступный список рекламы, проверка сразу после запуска, падение ядра |
| `performance` | «Производительность»: первый запуск, пределы, сохранение, что получают ядра |
| `quit_main`, `quit_connected`, `quit_dialog`, `quit_page` | полный выход |
| `quit_early` | выход сразу после запуска, пока Feno ещё читает список программ |
| `config` | просмотр конфигурации |
| `routes` | исключения двух серверов одной подписки: маршруты, DNS, трафик |
| `old_names`, `device_id` | ссылки и маршруты с прежним именем, идентификатор устройства |
| `known_names` | провайдер, который отдаёт серверы только приложениям из своего списка |
| `pins` | сервер со своим сертификатом: отпечаток берётся из конфигурации, которую провайдер отдаёт Happ |
| `address_lists` | правила провайдера со списками `geosite:` и `geoip:`: файлы из комплекта, загрузка недостающего без вопросов |
| `second_copy` | ссылки и файлы, открытые вторым запуском |
| `headless` | запуск без окна: состояние, одна копия на папку, остановка |
| `lists`, `latency` | большие списки, «Самый быстрый» |
| `bypass_first`, `route_lists`, `app_services` | «Без VPN» важнее остального, изменение списков на ходу, все процессы приложения |
| `with_provider` | ваши списки вместе с правилами провайдера |
| `updates` | кнопка «Проверить обновления»: новой версии нет, нет ответа, есть новая, файл повреждён |
| `shortcut` | ярлык на рабочем столе Windows: вопрос при запуске и переключатель |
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
2. Пробная сборка без публикации: «Actions» → «Feno Release» → «Run workflow».
3. Отправьте тег вида `v1.0.0` или создайте на сайте выпуск с таким тегом и отметкой «pre-release»: она снимется сама, когда файлы будут готовы. Процесс `.github/workflows/release.yml` соберёт установщик для Windows (`Feno-Setup.exe`), два образа для macOS (`.dmg` для Apple и для Intel), четыре архива для обновлений и Linux и пять файлов для Android и опубликует их вместе, когда все сборки будут готовы. Обычный push в `main` ничего не выпускает.

Имена файлов менять нельзя, а архивы убирать из выпуска тоже: по ним программа находит своё обновление (`src/ui/fenosa/Updates.cpp`, на Android `Updates.kt`).

Программа называется Feno. Прежнее имя осталось там, где его ждут: папка данных `FenOsa`, ссылки `fenosa://`, копии `.fenosabackup`, переменные `FENOSA_…` и цель сборки `FenOsa` в CMake.

## Упаковка

Файлы для выпуска собирает `.github/workflows/release.yml`.

- **Windows:** `script/build_installer.sh <версия> <папка с Feno.exe> <куда>` делает `Feno-Setup.exe` из `script/windows_installer.iss`. Нужен Inno Setup 6.7 или новее, на машинах GitHub он есть. Установка без вопросов: `/VERYSILENT /SUPPRESSMSGBOXES`, папка — `/DIR="…"`, без ярлыка — `/DESKTOPSHORTCUT=0`. Тихое удаление (`unins000.exe /VERYSILENT /SUPPRESSMSGBOXES`) данные сохраняет.
- **macOS:** `script/build_dmg.sh <Feno.app> <файл.dmg>`, вид окна — в `script/dmg_settings.py`.
- **Картинки** обоих рисует `script/installer_art.py`, результат лежит в `res/installer`.

Обновление ставит сама программа из архива `.zip` (`res/fenosa/update.ps1`, `update.sh`), установщик для этого не нужен. Поэтому Feno ставится в папку, куда можно писать без прав администратора.

Сценарии ниже остались для пакетов, в выпуск они не входят и ещё не запускались.

| Что | Чем |
|:--|:--|
| Windows, архивы для других процессоров | `script/deploy_windows.sh`, `script/pack_release.sh windows <версия>` |
| macOS, `.app` | `script/deploy_macos.sh`, `script/pack_release.sh macos <версия>` |
| Linux: zip, deb, rpm | `script/deploy_linux64.sh`, `script/pack_release.sh linux-amd64 <версия>` (или `linux-arm64`), внутри `pack_debian.sh` и `pack_rpm.sh` |

- Программа для macOS подписана только локально (`codesign --sign -`), без сертификата Apple. На чужом Mac её придётся один раз разрешить: «Системные настройки» → «Конфиденциальность и безопасность» → «Всё равно открыть».
- Параметры для сборок дистрибутивов: `-DFENOSA_CORE_IN_PATH=1` (ядро ищется в `PATH`), `-DFENOSA_ELEVATION_HINT="…"` (что посоветовать, если права ядру выдать нельзя), `-DFENOSA_DESKTOP_EXEC="…"` (команда для автозапуска и ссылок).
- Файлы для Windows не подписаны, поэтому возможно предупреждение SmartScreen.
- Сборка на GitHub берёт Qt, Go и OpenSSL из репозиториев `throneproj`.
