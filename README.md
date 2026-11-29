# ParkingAnalytics

C++17-программа для анализа заполненности парковки по неподвижным изображениям: YOLOv8 ONNX через ONNX Runtime C API, детекция автомобилей, tiling, работа с зонами, визуализация и экспорт CSV/JSON.

Основная программа не использует Python. Python можно применять только для подготовки данных и инспекции модели вне проекта.

## Что реализовано

- Загрузка ONNX-модели через динамически подключаемый `onnxruntime.dll`.
- Поддержка выходных тензоров YOLOv8 `[1, 84, 8400]` и `[1, 8400, 84]`.
- Фильтрация классов COCO `car=2`, `motorcycle=3`, `bus=5`, `truck=7`.
- Letterbox-препроцессинг: BGR → RGB, HWC → CHW, нормализация на `[0, 1]`.
- Постпроцессинг: выбор лучшего класса, confidence threshold, class-wise NMS.
- Обработка целого кадра или tiling `rows × cols` с overlap и merge_duplicates по IoU.
- Полигональные зоны `parking` и `exclude`; `exclude` имеет приоритет.
- Принадлежность автомобиля зоне определяется по нижней центральной точке bbox.
- Визуализация bbox, классов, confidence, зон и итоговых чисел.
- Результаты: `detections.csv`, `occupancy.csv`, `tracks.csv`, `summary.json`, `processing.log`, `preview/`.
- Простое отслеживание автомобилей между снимками с устойчивыми `track_id` и историей наблюдений.
- Редактор зон на OpenCV HighGUI с сохранением в YAML.
- Unit-тесты на GoogleTest.

## Зависимости

Установка в MSYS2 UCRT64:

```sh
pacman -S --needed \
  mingw-w64-ucrt-x86_64-gcc \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-make \
  mingw-w64-ucrt-x86_64-opencv \
  mingw-w64-ucrt-x86_64-yaml-cpp \
  mingw-w64-ucrt-x86_64-gtest \
  mingw-w64-ucrt-x86_64-qt6-5compat
```

`qt6-5compat` нужен для OpenCV HighGUI и редактора зон. Зависимости одинаковы для запуска и сборки: `build/bin/*.exe` ищут DLL из `C:\msys64\ucrt64\bin`, поэтому запуск из обычного PowerShell без изменения `PATH` завершится ошибкой загрузки DLL.

ONNX Runtime используется как официальный NuGet package `Microsoft.ML.OnnxRuntime`. Проект не линкуется с импортной `.lib`: C API загружается динамически через `LoadLibraryW`, но CMake обязан найти совместимые заголовок и DLL. Задайте переменную `ONNXRUNTIME_ROOT` через переменную окружения или аргумент `-D` и укажите каталог распакованного пакета:

- `<ORT_ROOT>/build/native/include/onnxruntime_c_api.h`
- `<ORT_ROOT>/runtimes/win-x64/native/onnxruntime.dll`

CMake ищет только внутри `ONNXRUNTIME_ROOT`; случайная `onnxruntime.dll` из `C:\Windows\System32` не используется. Если версии DLL и заголовка не совпадают, сборка может пройти, но программа упадёт при проверке `OrtGetApiBase`.

Модель по умолчанию: `models/yolov8.onnx`. Это официальный Ultralytics YOLOv8s ONNX asset:

```text
https://github.com/ultralytics/assets/releases/download/v8.4.0/yolov8s.onnx
```

Если у модели фиксированный input size, программа использует его и игнорирует `detector.imgsz`.

## Сборка

```powershell
$env:ONNXRUNTIME_ROOT = 'C:\path\to\extracted\Microsoft.ML.OnnxRuntime'
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release `
  -DONNXRUNTIME_ROOT="$env:ONNXRUNTIME_ROOT"
cmake --build build -j 4
ctest --test-dir build --output-on-failure
```

CMake копирует `onnxruntime.dll` в `build/bin` и создаёт `build/compile_commands.json`. Остальные DLL ищутся через `PATH`, поэтому запускайте из MSYS2 UCRT64 shell или добавьте `C:\msys64\ucrt64\bin` в `PATH`.

## VS Code

Рабочая конфигурация лежит в `.vscode/settings.json` и `.vscode/c_cpp_properties.json`. Требуются расширения `ms-vscode.cmake-tools` и `ms-vscode.cpptools`. CMake Tools использует CMake из `C:/Program Files/CMake/bin/cmake.exe`, генератор `MinGW Makefiles` и компиляторы `C:/msys64/ucrt64/bin/gcc.exe` / `g++.exe`. IntelliSense получает настройки через `configurationProvider: ms-vscode.cmake-tools` и `build/compile_commands.json`, а не через вручную прописанные `includePath`. Если ONNX Runtime распакован в другой каталог, измените `cmake.configureSettings.ONNXRUNTIME_ROOT` в `.vscode/settings.json` или задайте переменную окружения `ONNXRUNTIME_ROOT`.

## Запуск

Из корня проекта:

```sh
./build/bin/parking_analytics.exe config/settings.yaml
```

или из PowerShell:

```powershell
$env:PATH = 'C:\msys64\ucrt64\bin;' + $env:PATH
.\build\bin\parking_analytics.exe config\settings.yaml
```

Файл конфигурации должен лежать в `<project>/config/`, чтобы относительные пути `models/`, `data/input/`, `data/output/` разрешались от корня проекта.

## Отслеживание

`tracks.csv` содержит по строке на каждое достоверное наблюдение автомобиля в parking-зоне: `timestamp`, `filename`, `track_id`, класс, confidence, bbox, `bottom_x/bottom_y`, зону, тип соответствия (`new`/`matched`) и первое/последнее наблюдение трека. ID присваиваются только parking-детекциям; `exclude` и `outside` не трекуются.

Сопоставление между соседними снимками консервативное: одинаковый class id, IoU ≥ 0.40, расстояние между центрами ≤ 0.50 от максимальной стороны bbox, похожие размеры, временной разрыв ≤ 5 минут и пропуск не более 2-х снимков. Если соответствие сомнительно, создаётся новый ID. Время берётся только из `ImageLoader`: имя файла или `last_write_time`; при `unknown` временной ворота отключается, но остальные ворота работают.

Отсутствие детекции не означает, что автомобиль уехал: трек ещё несколько кадров остаётся активным, а `first_seen`/`last_seen` показывают только реальные наблюдения. При минутном интервале пропуск въезда/выезда возможен, поэтому время нахождения и оборачиваемость нельзя считать точными без дополнительных снимков.

## Редактор зон

```sh
./build/bin/parking_analytics.exe editor config/settings.yaml data/input/image.jpg
```

Если изображение не указано, берётся первое из `paths.images`.

Клавиши:

- `LMB` — добавить точку полигона
- `U` — удалить последнюю точку
- `C` — очистить текущий полигон
- `Enter` — завершить текущий полигон
- `N` — создать новую зону
- `E` — переключить тип зоны `parking`/`exclude`
- `Tab` — выбрать следующую зону
- `D` — удалить выбранную зону
- `S` — сохранить зоны в YAML
- `H` — скрыть/показать подсказку
- `Esc` — выйти без сохранения

Новые зоны получают имена `zone_1`, `zone_2`, ... Пока `zones: []`, все найденные автомобили попадают в `outside`.

## Конфигурация

Основные параметры `config/settings.yaml`:

- `paths.model`, `paths.images`, `paths.output`
- `detector.confidence` — порог confidence
- `detector.iou` — порог NMS
- `detector.imgsz` — размер входа, если модель динамическая
- `detector.device` — сейчас поддерживается `cpu`
- `detector.classes` — разрешённые COCO class ids
- `detector.mode` — `whole` или `tiling`
- `detector.tiling.rows`, `cols`, `overlap`, `merge_iou`
- `preview.enabled`, `preview.every_n`
- `processing.max_images` — `0` означает все изображения
- `zones` — список полигонов с `name`, `type` и нормализованными точками

## Тесты

```sh
cmake --build build -j 4
./build/bin/parking_tests.exe
```

В текущей конфигурации 19 тестов покрывают геометрию зон, приоритет `exclude`, occupancy, letterbox, merge_duplicates, построение tile, связь детекций с зонами, цвета bbox и отслеживание между снимками.
