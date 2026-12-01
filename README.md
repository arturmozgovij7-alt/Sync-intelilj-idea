# FounderUpdater

Невеликий фоновий Windows-оновлювач для двох репозиторіїв GitHub:

- `Founder-Client` — клієнт Minecraft;
- `founder-site` — сайт.

Після запуску Windows оновлювач непомітно працює у фоні. Коли з'являється процес IntelliJ IDEA (`idea64.exe` або `idea.exe`), він чекає 8 секунд і синхронізує обидва репозиторії.

## Як він оновлює проєкти

- Якщо вказана папка вже є Git-клоном потрібного репозиторію і в ній немає незбережених змін, виконується `git pull --ff-only`.
- Якщо є локальні або незакомічені файли, репозиторій пропускається. Збережіть їх, закомітьте та запуште зміни або вручну розберіться з ними перед наступним запуском IntelliJ.
- Якщо в папці лежить стара розпакована копія без Git, вона перейменовується в сусідню папку з суфіксом `.backup-ДАТА-ЧАС`, а в початковий шлях клонується актуальна версія. Старі файли не видаляються.
- Якщо адреса `origin` у Git-клоні відрізняється від налаштованої, папка пропускається.

## Налаштування

Відредагуйте `updater.ini` до першого запуску. Значення `client_path` і `site_path` за замовчуванням створюють папки `projects\Founder-Client` та `projects\founder-site` поруч із програмою. Щоб оновлювати наявні папки, вкажіть їхні повні шляхи, наприклад:

```ini
client_path=C:\Users\ВашеІм'я\IdeaProjects\Founder-Client
site_path=C:\Users\ВашеІм'я\IdeaProjects\founder-site
```

Кожен учасник команди має налаштувати шляхи до своїх локальних проєктів.

## Збірка та встановлення

Потрібні Git for Windows, CMake та MSVC. У Visual Studio Installer має бути встановлено workload **Desktop development with C++**, MSVC x64/x86 і один Windows SDK. Компонент **C++ CMake tools for Windows** потрібен для відкриття CMake-проєкту у Visual Studio.

Відкрийте **Developer Command Prompt for Visual Studio** у цій папці й виконайте:

```bat
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=cl.exe -DCMAKE_CXX_COMPILER=cl.exe
cmake --build build --config Release
```

Якщо `cmake` не знайдено, запускайте CMake з Visual Studio за повним шляхом до `Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`.

Перед встановленням налаштуйте шляхи в `build\updater.ini` — це конфігурація, яку читатиме зібраний `.exe`. Потім один раз зареєструйте програму в автозапуску Windows:

```powershell
powershell -ExecutionPolicy Bypass -File .\install.ps1
```

Інсталятор додає `FounderUpdater.exe` до автозапуску поточного користувача та запускає його приховано. Жодного вікна чи значка в панелі завдань програма не створює. Журнал роботи буде в `%LOCALAPPDATA%\FounderUpdater\updater.log`.

Переглянути останні повідомлення можна так:

```powershell
Get-Content "$env:LOCALAPPDATA\FounderUpdater\updater.log" -Tail 30
```

Учасники команди мають окремо зібрати й встановити оновлювач та налаштувати власні локальні шляхи. IntelliJ потрібно відкривати з тих самих папок, які прописані в `updater.ini`.
