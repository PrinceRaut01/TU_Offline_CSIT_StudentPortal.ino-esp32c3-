# TU CSIT Registration Portal – ESP-IDF Project

ESP32-C3 Super Mini running a captive-portal student registration system with
an SSD1306 72×40 OLED live monitor dashboard.

## Hardware

| Component        | GPIO  |
|-----------------|-------|
| OLED SDA        | GPIO 5|
| OLED SCL        | GPIO 6|
| Built-in LED    | GPIO 8|

- Board : ESP32-C3 Super Mini
- Display: SSD1306 OLED 72×40 (I2C, addr 0x3C)
- Flash  : 4 MB

## Features

- **SoftAP**: SSID `TU-CSIT-REG` (open, no password)
- **Captive Portal**: DNS redirect → registration form opens automatically
- **Registration**: Name, Symbol No., College, Semester, Contact, Email, Address, DOB
- **Admin Panel**: Search, view all students, download CSV, clear all
- **PDF Download**: Per-student PDF (valid PDF-1.4, opens in any viewer)
- **OLED Dashboard**: 8 rotating screens – system status, network, registrations,
  storage, downloads, device health, activity log, live monitor
- **LED Control**: ON / OFF / BLINK via web
- **Face Animations**: Happy / Sad / Blink on OLED
- **Web Dashboard**: `/dashboard` with AJAX auto-refresh and OLED/LED controls
- **LittleFS**: Stores students.json, stats.json, logo.png persistently

## Project Structure

```
tu_csit_web/
├── CMakeLists.txt
├── partitions.csv          ← 2 MB app + 2 MB LittleFS
├── sdkconfig.defaults
├── littlefs/
│   └── logo.png            ← TU logo served at /logo.png
├── main/
│   ├── CMakeLists.txt
│   ├── idf_component.yml   ← pulls joltwallet/littlefs from component registry
│   └── main.c
└── components/
    ├── event_logger/       ← thread-safe circular event log
    ├── stats_manager/      ← runtime statistics (saved to LittleFS)
    ├── storage_manager/    ← LittleFS mount + student CRUD (JSON)
    ├── wifi_manager/       ← SoftAP + event handler
    ├── dns_server/         ← UDP port-53 captive portal DNS
    ├── html_renderer/      ← all HTML page generators (embedded CSS, no CDN)
    ├── pdf_manager/        ← minimal PDF-1.4 generator
    ├── csv_manager/        ← UTF-8 CSV with BOM for Excel
    ├── oled_manager/       ← SSD1306 driver + 8-screen dashboard task
    └── http_server/        ← all route handlers (esp_http_server)
```

## Build & Flash Commands

Open **ESP-IDF Terminal** (or run `get_idf` in your terminal first).

### Step 1 – Set target chip

```powershell
idf.py set-target esp32c3
```

### Step 2 – Download dependencies (joltwallet/littlefs)

```powershell
idf.py update-dependencies
```

### Step 3 – (Optional) Configure

```powershell
idf.py menuconfig
```
Key settings to verify:
- `Serial flasher config → Flash size` → **4 MB**
- `Partition Table` → **Custom partition table CSV**

### Step 4 – Build

```powershell
idf.py build
```

### Step 5 – Flash firmware

```powershell
idf.py -p COM3 flash
```
Replace `COM3` with your actual COM port (check Device Manager).

### Step 6 – Flash LittleFS image (logo + any pre-loaded files)

```powershell
# The build system creates the LittleFS image automatically from the littlefs/ folder.
# Flash it with:
idf.py -p COM3 littlefs-flash
```

If `littlefs-flash` is not available, use:

```powershell
python $env:IDF_PATH\components\littlefs\littlefs_create_partition_image.py `
    --partition-size 0x200000 `
    --image-file build\littlefs.bin `
    littlefs

esptool.py -p COM3 write_flash 0x200000 build\littlefs.bin
```

### Step 7 – Monitor serial output

```powershell
idf.py -p COM3 monitor
```
Press `Ctrl+]` to exit.

### All-in-one (build + flash + monitor)

```powershell
idf.py -p COM3 flash monitor
```

## Web Routes

| Route                    | Description                    |
|--------------------------|-------------------------------|
| `GET /`                  | Registration form (captive portal) |
| `POST /post`             | Submit registration            |
| `GET /admin`             | Admin panel (`?search=query`)  |
| `GET /clear`             | Delete all records             |
| `GET /download`          | Download CSV                   |
| `GET /student?symbol=X`  | Student detail page            |
| `GET /studentpdf?symbol=X` | Download student PDF         |
| `GET /logo.png`          | TU logo from LittleFS          |
| `GET /dashboard`         | Live stats dashboard           |
| `GET /api/stats`         | JSON stats (AJAX)              |
| `GET /message?msg=X`     | Display text on OLED           |
| `GET /face?type=Happy`   | Show face (Happy/Sad/Blink)    |
| `GET /led?mode=ON`       | LED control (ON/OFF/BLINK)     |
| `GET /speed?value=150`   | OLED scroll speed (ms)         |

## OLED Dashboard Screens

The OLED auto-rotates every 4 seconds through 8 screens:

1. **System Status** – ONLINE / WiFi AP / Web Server
2. **Network** – SSID, IP, connected clients
3. **Registrations** – total, session, PDF, CSV counts
4. **Storage** – LittleFS used/free KB + bar graph
5. **Downloads** – PDF / CSV / admin / message counts
6. **Device Health** – free heap KB, uptime, heap bar
7. **Activity Log** – last 4 events
8. **Live Monitor** – last 4 events with timestamps

## VS Code IntelliSense

The "cannot open source file" warnings in VS Code disappear automatically
after the first `idf.py build` (which generates `build/compile_commands.json`).
The `.vscode/c_cpp_properties.json` has been pre-configured with the component
include paths.

If the riscv32 compiler path is different on your machine, update
`.vscode/c_cpp_properties.json` → `compilerPath` to point to your actual
`riscv32-esp-elf-gcc.exe`.
