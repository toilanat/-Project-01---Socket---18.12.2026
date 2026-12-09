# Ứng dụng Trò chuyện & Chia sẻ Tệp mạng LAN (Dòng lệnh)

Ứng dụng trò chuyện ngang hàng (peer-to-peer) và truyền tệp tin chạy trên giao diện dòng lệnh được viết bằng C++17, sử dụng **UDP broadcast** để tự động tìm kiếm người dùng trong mạng nội bộ và **luồng TCP** để nhắn tin cũng như gửi tệp tin tin cậy.

---

## Tính năng chính

- **Tự động tìm kiếm trong mạng LAN (UDP cổng 9999):** Tự động phát hiện các người dùng khác trong cùng mạng Wi-Fi/LAN và loại bỏ những người dùng mất kết nối sau 10 giây không phản hồi.
- **Trạng thái hoạt động:** Chuyển đổi linh hoạt giữa trạng thái `online` (trực tuyến) và `away` (vắng mặt).
- **Trò chuyện đa người dùng (TCP):** Nhắn tin hai chiều theo thời gian thực với thông báo tin nhắn chưa đọc khi có tin nhắn đến từ các cuộc trò chuyện nền.
- **Giao diện dòng lệnh không gây nghẽn (Non-Blocking Console UI):** Tin nhắn đến được chèn phía trên dòng nhập liệu hiện tại mà không làm mất hay xáo trộn nội dung bạn đang gõ dở.
- **Truyền tệp tin chạy nền (TCP):** Gửi tệp nhị phân kèm thanh hiển thị tiến độ phần trăm mà không làm gián đoạn việc nhắn tin; các tệp nhận được tự động lưu vào thư mục `downloads/`.

---

## Tổng quan kiến trúc

- **UDP (Phi kết nối):** Phát gói tin báo danh `HELLO|<tên>|<cổng_tcp>|<trạng_thái>` mỗi 3 giây.
- **TCP (Hướng kết nối):** Xử lý việc bắt tay định danh (`IDENT`), khung tin nhắn văn bản kèm độ dài (`MSG|<độ_dài>|`), luồng dữ liệu tệp nhị phân (`FILE|<tên_tệp>|<kích_thước>|`), và ngắt kết nối chủ động (`BYE|`) bằng mô hình mỗi kết nối một luồng nhận riêng biệt.

---

## Hướng dẫn biên dịch

### Windows (MinGW-w64 / MSYS2)
```bash
g++ -std=c++17 -O2 lanchat.cpp -lws2_32 -o lanchat.exe
```

### Windows (MSVC Developer Command Prompt)
```cmd
cl /std:c++17 /EHsc /O2 lanchat.cpp ws2_32.lib
```

### Linux / macOS
```bash
g++ -std=c++17 -O2 -pthread lanchat.cpp -o lanchat
```

---

## Hướng dẫn sử dụng

### Tham số dòng lệnh
```bash
./lanchat --name <Tên_hiển_thị> [--port <Cổng_TCP>] [--bcast <IP_Broadcast>]
```

- `--name`: Tên hiển thị của bạn trong mạng (bắt buộc).
- `--port`: Cổng lắng nghe TCP cục bộ (mặc định: `5000`).
- `--bcast`: Địa chỉ broadcast UDP (mặc định: `255.255.255.255`).

---

### Chế độ 1: Chạy thử nghiệm nhiều cửa sổ trên cùng một máy tính
Mở nhiều cửa sổ dòng lệnh (Terminal / PowerShell), gán cho mỗi cửa sổ một tên và cổng TCP khác nhau, đồng thời dùng `--bcast 127.255.255.255`:

```bash
# Cửa sổ 1
./lanchat --name Quan --port 5001 --bcast 127.255.255.255

# Cửa sổ 2
./lanchat --name Minh --port 5002 --bcast 127.255.255.255

# Cửa sổ 3
./lanchat --name Huy --port 5003 --bcast 127.255.255.255
```

### Chế độ 2: Chạy trên nhiều máy tính cùng mạng Wi-Fi / LAN
Bỏ qua tham số `--bcast` để sử dụng địa chỉ broadcast mặc định của mạng. Nếu Windows Defender Firewall hiển thị thông báo, hãy tích chọn **Private networks** và nhấn **Allow access**.

```bash
# Máy tính 1
./lanchat --name Quan --port 5000

# Máy tính 2
./lanchat --name Minh --port 5000
```

---

## Danh sách câu lệnh

| Lệnh | Mô tả |
| :--- | :--- |
| `/list` | Hiển thị danh sách người dùng trực tuyến kèm số thứ tự, tên, địa chỉ IP và trạng thái |
| `/chat <tên\|số>` | Mở cuộc trò chuyện với người dùng được chọn theo tên hoặc số thứ tự |
| `<văn bản bất kỳ>` | Gửi tin nhắn trò chuyện tới người đang kết nối hiện tại |
| `/send <tệp>` | Gửi một tệp tin tới người đang trò chuyện hiện tại |
| `/leave` | Rời khỏi cuộc trò chuyện hiện tại và quay về màn hình chờ chính |
| `/status <online\|away>` | Thay đổi trạng thái hoạt động của bạn (phát qua UDP) |
| `/help` | Hiển thị bảng hướng dẫn các câu lệnh |
| `/quit` | Ngắt kết nối gọn gàng và thoát chương trình |

---

## Ví dụ phiên làm việc

```text
$ ./lanchat --name Quan --port 5001 --bcast 127.255.255.255
[*] Listening on TCP port 5001
[*] Broadcasting presence on UDP port 9999
[*] Minh (127.0.0.1) is online
> /list
  1. Minh   (127.0.0.1)  online
> /chat Minh
[*] Connected to Minh (127.0.0.1:5002)
> Chào Minh, bạn sẵn sàng demo chưa?
[Quan] Chào Minh, bạn sẵn sàng demo chưa?
[Minh] Rồi! Gửi slide cho mình nhé
> /send slides.pdf
[*] Sending slides.pdf (2.4 MB) ... 100%  Done.
> /status away
[*] Status set to away
> /leave
[*] Left chat with Minh
> /quit
[*] Bye!
```

---

## Xử lý sự cố thường gặp

1. **Không tìm thấy người dùng qua `/list` trên Windows:** Hãy kiểm tra và cho phép `lanchat.exe` đi qua Windows Defender Firewall trên cả mạng **Private** và **Public** (mở cổng UDP `9999` và cổng TCP đã chọn).
2. **Không tìm thấy tệp khi dùng `/send`:** Hãy nhập đường dẫn tương đối từ thư mục đang chạy `lanchat` (ví dụ: `/send tai_lieu.pdf`) hoặc nhập đường dẫn đầy đủ tới tệp tin.