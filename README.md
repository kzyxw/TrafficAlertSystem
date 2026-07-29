# 🚦 Multi-Process Traffic Alert Platform (SO2)

A robust, multi-process distributed system designed for real-time traffic alert dissemination and monitoring. Built natively in **C/C++** using the **Win32 API**, the system orchestrates inter-process communication (IPC) and synchronization between a central controller, multiple digital traffic panels (Placares), and graphical monitoring dashboards (Monitors).

---

## 👥 Project Context & Contributions
This project was developed as a team assignment for the **Operative Systems 2** course at **ISEC**.

---

## 🏗️ Core Architecture & Design Patterns

The platform is designed around a **Client-Server Architecture** combined with the **Observer Pattern** to ensure decoupled communication and reliable synchronization across distinct process boundaries.

```mermaid
graph TD
    subgraph Central Process [Central Controller]
        C[Central.c]
        T1[ThreadPipe - Connection Doorman]
        T2[ThreadLerPlacares - Overlapped Reader]
        T3[ThreadCountdownSHM - Countdown Timer]
        C_SHM[SHM Buffer]
    end

    subgraph Placar Processes [Traffic Panels - Placares 1..20]
        P[Main.c - Placar]
        P_T1[threadLerCmd - Command Line CLI]
        P_T2[threadAlertas - Alert Listener]
        P_Timer[Waitable Timer]
    end

    subgraph Monitor Processes [GUI Dashboards]
        M[monitor.c - Win32 GUI]
        M_T1[ThreadMonitorListener - SHM Event Listener]
        M_Paint[Double-Buffered Paint Engine]
    end

    Registry[(Windows Registry)]

    %% Connections
    T1 <-->|Pipe Connect| P
    P_T2 <-->|Named Pipe Duplex Overlapped I/O| T2
    P -->|Get/Set Pipe Name| Registry
    C_SHM ===>|Shared Memory: File Mapping| M
    T3 -.->|Named Event: SyncPlataformaEvent| M_T1
    T3 -.->|Named Mutex: SyncPlataformaMutex| M
    M_T1 -->|Trigger Repaint| M_Paint
```

### 1. Architectural Roles
*   **Central (Server)**: The system kernel. It coordinates connections, assigns unique IDs to traffic panels (Placares), publishes/cancels alerts, manages shared memory, and coordinates system-wide shutdown.
*   **Placar (Client Panel)**: Console-based client representing a physical traffic display. Connects to the Central via Named Pipes, registers itself, receives alerts, manages individual alert countdowns via kernel timers, and reports status back.
*   **Monitor (Observer GUI)**: A graphical Windows desktop application that opens a read-only mapping of the shared memory to display all active alerts. It uses kernel events to repaint only when updates occur.

### 2. Design Patterns Applied
*   **Observer Pattern**: Implemented across processes using **Shared Memory (File Mapping)** and **Named Events**. The Monitors observe changes in the shared memory, which are signaled by the Central using `SyncPlataformaEvent`.
*   **Double Buffering**: Employed in the Monitor GUI rendering loop (`WM_PAINT`) using GDI memory device contexts (`memDC` and `memBitmap`) to eliminate screen flickering and provide smooth visual updates.
*   **Producer-Consumer / Thread Pools**: Multi-threaded architecture utilizing specialized threads in each process:
    *   *Central*: `ThreadPipe` (listens for incoming pipes), `ThreadLerPlacares` (asynchronously reads client messages), and `ThreadCountdownSHM` (updates shared state countdowns).
    *   *Placar*: `threadLerCmd` (consumes user stdin commands) and `threadAlertas` (consumes network updates).
    *   *Monitor*: `ThreadMonitorListener` (listens to cross-process modification signals).

---

## 🛠️ Technical Features & Functionality

### 🔗 1. Inter-Process Communication (IPC)
*   **Asynchronous Named Pipes**: Communication between `Central` and `Placares` uses full-duplex named pipes configured with `PIPE_ACCESS_DUPLEX` and `FILE_FLAG_OVERLAPPED`. This prevents network I/O from blocking the main execution loops.
*   **Shared Memory (File Mapping)**: Real-time board state (`SHM_ALERTA` containing 20 slots) is shared with `Monitor` processes via Windows File Mapping (`CreateFileMapping`, `MapViewOfFile`), allowing zero-copy memory reads.

### 🔒 2. Synchronization Primitives
*   **Named Mutexes**: Access to shared memory is guarded by `SyncPlataformaMutex` (`CreateMutex`, `WaitForSingleObject`) to guarantee thread safety and prevent race conditions between the Central writer and multiple Monitor readers.
*   **Named Events**: A manual-reset named event (`SyncPlataformaEvent`) notifies the Monitor listener threads of alert duration modifications or shutdown commands, completely eliminating high-CPU polling.
*   **Asynchronous Overlapped I/O**: `ReadFile` and `WriteFile` operations on named pipes use the `OVERLAPPED` structure, allowing the Central to wait for multiple handles using `WaitForMultipleObjects` and retrieve results via `GetOverlappedResult`.

### ⏱️ 3. Kernel Timers
*   **Waitable Timers**: Instead of busy-waiting or thread sleeping, the `Placar` utilizes kernel-level waitable timers (`CreateWaitableTimer`, `SetWaitableTimer`) to handle alert duration constraints. The timer operates asynchronously, notifying the event-loop when a display alert has expired.

### 💾 4. Persistent Configurations
*   **Windows Registry Integration**: The `Placar` application writes and reads its configured pipe name (`NPIPE`) to/from the Windows Registry path `HKEY_CURRENT_USER\Software\TrabSO2\`. If a command-line argument is omitted, the configuration persists from previous runs.

### 🎨 5. Custom Win32 GDI Rendering
*   The Monitor application utilizes raw GDI calls to render a dark-themed UI dashboard.
*   Supports customized UI fonts ("Segoe UI" semibold and regular), card-based panel listings with color-coded alerts (Yellow for IDs, White for messages, Red for durations), and connection-status indicators.
*   Supports keyboard-based pagination (`Page Up` / `Page Down` keys) when more than the configured number of alerts are active.

---

## 💻 Tech Stack & Dependencies

*   **Language**: C / C++ (compiled with Microsoft Visual C++ Compiler)
*   **APIs**: Win32 SDK (Windows Kernel, GUI, Registry, IPC APIs)
*   **Development Tools**: Microsoft Visual Studio (Solution file `.sln` and `.vcxproj` included)
*   **Libraries / Headers**:
    *   `<windows.h>` (core OS services)
    *   `<tchar.h>` (Unicode / ANSI portable mapping)
    *   `<stdio.h>`, `<fcntl.h>`, `<io.h>` (Standard Input/Output and file controls)

---

## ⚙️ Compilation & Build Guide

### Prerequisites
*   Windows OS (XP or later, tested on Windows 10/11)
*   **Visual Studio** (2019 / 2022 recommended) with the **Desktop Development with C++** workload installed.

### Steps
1.  Open the solution file `ProjetoSO2.sln` in Visual Studio.
2.  Set the build configuration to **Debug** or **Release** and architecture to **x86** or **x64**.
3.  Right-click the Solution in the Solution Explorer and click **Build Solution** (or press `Ctrl+Shift+B`).
4.  The compiled binaries (`Central.exe`, `Placar.exe`, `Monitor.exe`) will be generated in the output directories (typically `$(SolutionDir)Debug\` or `$(SolutionDir)Release\`).

---

## 🚀 Execution & Usage

The components must be executed in order, passing the required arguments.

### Step 1: Run the Central Controller
Run `Central.exe` from the command line, passing the named pipe identifier as the first parameter. Optionally, you can override the shared memory and synchronization names.

```cmd
Central.exe mypipe [nome_shm] [nome_sync]
```
*Example:*
```cmd
Central.exe TransitoPipe
```

### Step 2: Launch one or more Monitors (GUI)
Start `Monitor.exe`. It will automatically attempt to open the shared memory and wait for the Central. If you customized the memory names on the Central, you can reconfigure them in the Monitor UI:
1.  Open `Monitor.exe`.
2.  Go to `Ficheiro` -> `Configuração` in the menu.
3.  Enter the configured Shared Memory and Sync Names, and click **OK**.

### Step 3: Run the Traffic Panels (Placares)
Launch one or more instances of `Placar.exe`. You can pass the pipe name via command line. If omitted, it will attempt to fetch the name from the Windows Registry (which is set on the first run).

```cmd
Placar.exe mypipe
```
*   When launched, the Placar stays in a standby state. Type **`ligar`** and press **Enter** to register with the Central.
*   The Central will assign the Placar a unique ID (e.g. `1`, `2`, `3`).

---

## 🕹️ Command Reference

### Central CLI Commands
*   `listar`: Displays a list of all currently connected traffic panels and their active alert status.
*   `alerta <msg> <duracao_seg> <id_placar>`: Broadcasts a traffic alert.
    *   `<msg>`: Message string (max 140 characters).
    *   `<duracao_seg>`: Display time in seconds.
    *   `<id_placar>`: Target Placar ID. Set to `0` to broadcast to **all** connected panels.
    *   *Example:* `alerta Acidente_A1 20 1` (Sends "Acidente A1" for 20s to Placar #1).
*   `cancelar <id_placar>`: Cancels the active alert on a specific Placar. Set to `0` to cancel all alerts.
    *   *Example:* `cancelar 1`
*   `encerrar`: Broadcasts a shutdown signal to all panels and monitors, cleans up all kernel objects, and exits.

### Placar CLI Commands
*   `ligar`: Connects the Placar to the Central named pipe.
*   `desligar`: Notifies the Central of voluntary disconnection, cleans up resources, and exits.

### Monitor Controls
*   `Page Up` / `Page Down`: Scroll through paginated lists of alerts if they exceed the max configured visible rows per page.
*   `Ficheiro` -> `Configuração`: Adjust the maximum alerts shown per page, and reconnect to customized Shared Memory/Sync names.
