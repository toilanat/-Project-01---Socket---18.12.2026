# -Project-01---Socket---18.12.2026
A peer-to-peer (P2P) console chat and file-sharing application written in C++17 using native **UDP** and **TCP** sockets. Every user runs the exact same executable—no central server is required.

---

## 1. Introduction & Architecture

This application deliberately combines both transport-layer protocols, assigning each to the task it handles best:

* **UDP (Port `9999`) — Peer Discovery & Presence:**
  * Broadcasts a `HELLO|<name>|<tcp_port>|<status>` datagram every **3 seconds** across the local network.
  * Automatically detects new peers coming online and removes inactive peers after a **10-second** timeout.
  * Supports live status updates (`online` or `away`).
* **TCP (Custom Port, default `5000`) — Reliable Chat & File Transfer:**
  * Opens direct peer-to-peer connections for guaranteed, ordered delivery of text messages and binary files.
  * Uses explicit application-layer framing (`IDENT`, `MSG`, `FILE`, `BYE`) to separate messages over the raw TCP byte stream.
  * Runs background receiver and file-sender threads so incoming messages and large file transfers never block your typing.

---

## 2. Prerequisites & Compilation

### Requirements
* A C++17 compatible compiler (`g++` via MinGW-w64/MSYS2 on Windows, `g++` on Linux, or `clang++` on macOS).
* Two or more computers connected to the same Wi-Fi/LAN, **or** multiple terminal windows on a single machine.

### Build Instructions

**Windows (MinGW / MSYS2):**
```powershell
g++ -std=c++17 -O2 lanchat.cpp -lws2_32 -o lanchat.exe
```

**Windows (MSVC Developer Command Prompt):**
```cmd
cl /std:c++17 /EHsc /O2 lanchat.cpp ws2_32.lib
```

**Linux / macOS:**
```bash
g++ -std=c++17 -O2 -pthread lanchat.cpp -o lanchat
```

> **Windows Firewall Note:** On your first run on Windows, allow `lanchat.exe` through **Private** (and Public, if needed) networks when prompted so UDP broadcast packets on port `9999` are not blocked.

---

## 3. How to Run

### Command-Line Arguments
```bash
./lanchat --name <YourName> [--port <TcpPort>] [--bcast <BroadcastIP>]
```
* `--name <YourName>` *(Required)*: Your display name shown to other peers.
* `--port <TcpPort>` *(Optional, default `5000`)*: The local TCP port your client listens on for incoming chats and files.
* `--bcast <BroadcastIP>` *(Optional, default `255.255.255.255`)*: Target broadcast IP for UDP discovery.

### Scenario A: Across Multiple Computers on the Same Wi-Fi / LAN
Run on each computer using the default broadcast address:
```bash
# Computer 1
./lanchat --name Quan --port 5000

# Computer 2
./lanchat --name Minh --port 5000
```

### Scenario B: Testing Multiple Instances on One Computer
Open separate terminal windows, give each instance a **unique `--port`**, and use the loopback broadcast address `127.255.255.255`:
```bash
# Terminal 1
./lanchat --name Quan --port 5001 --bcast 127.255.255.255

# Terminal 2
./lanchat --name Minh --port 5002 --bcast 127.255.255.255

# Terminal 3
./lanchat --name Huy --port 5003 --bcast 127.255.255.255
```

---

## 4. Available Commands

Any text starting with `/` is executed as a command. Any other text is sent directly as a chat message to your active chat partner.

| Command | Description |
| :--- | :--- |
| `/list` | Display all currently online users with their index number, name, IP address, and status. |
| `/chat <name\|number>` | Open or switch to a TCP chat session with the specified user (e.g., `/chat Minh` or `/chat 1`). |
| `<any text>` | Send a message to your current chat partner. |
| `/send <filepath>` | Send a file to your current chat partner in the background with progress updates. |
| `/leave` | Close your active chat view and return to the main prompt. |
| `/status <online\|away>` | Change your presence status broadcast to other peers. |
| `/help` | Display the list of available commands. |
| `/quit` | Notify connected peers (`BYE`), clean up sockets, and exit the application. |

---

## 5. Example Usage Session

```text
$ ./lanchat --name Quan --port 5000
[*] Listening on TCP port 5000
[*] Broadcasting presence on UDP port 9999
[*] Minh (192.168.1.12) is online
[*] Huy (192.168.1.20) is online
> /list
  1. Minh   (192.168.1.12)  online
  2. Huy    (192.168.1.20)  online
> /chat Minh
[*] Connected to Minh (192.168.1.12:5000)
> Hi Minh, are you ready for the demo?
[Quan] Hi Minh, are you ready for the demo?
[Minh] Yes! Send me the slides.
[*] New message from Huy (1 unread)
> /send slides.pdf
[*] Sending slides.pdf (2.4 MB) ... 25%
[*] Sending slides.pdf (2.4 MB) ... 50%
[*] Sending slides.pdf (2.4 MB) ... 75%
[*] Sending slides.pdf (2.4 MB) ... 100%  Done.
> /chat Huy
[*] Switched to Huy
[*] 1 unread message(s):
[Huy] Hey Quan, let me know when you're free!
> /quit
[*] Bye!
```

### Received Files
All files sent to you via `/send` are automatically saved inside a **`downloads/`** folder created in the same directory where you launched `lanchat`.