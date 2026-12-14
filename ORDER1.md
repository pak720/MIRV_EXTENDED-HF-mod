Tôi đang phát triển mod DLL 64-bit (`mirv_extended.dll`) cho bản game tại `F:\SteamLibrary\steamapps\common\HighFleet\Highfleet.exe` (đang mở sẵn trong Ghidra). Code project C++ của tôi nằm tại thư mục workspace hiện tại (`D:\MY_SIDE_PROJ\MY_SIDE_PROJ\HighfleetMIRV`), sử dụng C++20, MinHook và nlohmann-json.

Hãy thực hiện quy trình khép kín từ Reverse Engineering trên Ghidra đến viết code C++ và biên dịch DLL bằng trình biên dịch của Visual Studio 2026 theo 4 giai đoạn dưới đây.

**QUY TẮC BẮT BUỘC:** Hãy thực hiện xong **Giai đoạn 1** trước, sau đó **DỪNG LẠI** và xuất báo cáo chi tiết (địa chỉ RVA, chữ ký hàm, offset struct và mã giả Decompile liên quan) để tôi kiểm tra xác nhận. Chỉ tiến hành Giai đoạn 2, 3 và 4 sau khi tôi đồng ý.

---

### Giai đoạn 1: Dò tìm địa chỉ hàm & Struct trong Ghidra (`Highfleet.exe`)
1. Từ chuỗi `"m_missile_explosive_cluster"` tại `0x140373370` và chuỗi `"m_missile_fuze_type"`, hãy tìm các tham chiếu bộ nhớ (search bytes dạng Little Endian 64-bit trỏ tới địa chỉ chuỗi trên, ví dụ `70 33 37 40 01 00 00 00`) vì HighFleet ánh xạ thuộc tính `.seria` qua bảng con trỏ (pointer/reflection table).
2. Từ hàm nạp dữ liệu tìm được, xác định **offset** bên trong struct tên lửa lưu các trường:
   - Loại ngòi nổ (`fuze_type`) và đạn chùm (`explosive_cluster`)
   - Mã định danh / tên vật phẩm (`m_oid`, ví dụ `MDL_R3_MIRV_SILO`)
   - Tọa độ `(x, y)` và vector vận tốc `(vx, vy)`
   - Phe / chủ sở hữu (`faction` / `owner`)
3. Truy ngược các hàm sử dụng những offset này trong trận đánh để tìm:
   - **Hàm 1:** Hàm cập nhật bay / kích nổ / tách đạn của tên lửa (`Missile::Update` hoặc `Detonate/Cluster`).
   - **Hàm 2:** Hàm khởi tạo / bắn tên lửa nội bộ (`SpawnMissile`).
4. Đổi tên các hàm và biến tìm được trên Ghidra cho dễ đọc, sau đó xuất báo cáo gồm: **địa chỉ RVA** (tính từ image base `0x140000000`), **chữ ký hàm** (calling convention `__fastcall`, kiểu tham số, kiểu trả về) và **bảng offset struct**.

---

### Giai đoạn 2: Thiết kế logic MIRV (Chờ xác nhận sau Giai đoạn 1)
Thiết kế cơ chế MIRV đọc cấu hình động từ `Modloader/config/mirv.json` (gồm: `carrier_oid` mặc định `"MDL_R3_MIRV_SILO"`, `submunition_oid` mặc định `"MDL_NUKE_04"`, `warhead_count` mặc định `4`, `spread_angle_deg` mặc định `25.0`, `split_distance` mặc định `600.0`):
- Hook vào hàm Update/Detonation của tên lửa.
- Khi tên lửa đang bay có `m_oid` khớp với `carrier_oid` và khoảng cách tới mục tiêu (hoặc điều kiện kích nổ) đạt ngưỡng `split_distance`:
  - Gọi hàm `SpawnMissile` nội bộ `warhead_count` lần tại vị trí hiện tại của tên lửa mẹ, giữ nguyên phe (`owner`/`faction`), nhưng xoay góc vector vận tốc `(vx, vy)` tản đều trong khoảng `spread_angle_deg`.
  - Hủy tên lửa mẹ an toàn (xóa/vô hiệu hóa sạch sẽ mà không kích hoạt vụ nổ tại điểm tách).

---

### Giai đoạn 3: Viết code C++ hoàn chỉnh vào `dllmain.cpp`
1. Viết code vào `D:\MY_SIDE_PROJ\MY_SIDE_PROJ\HighfleetMIRV\dllmain.cpp` sử dụng `MinHook` (tính địa chỉ runtime bằng `(uintptr_t)GetModuleHandleA(nullptr) + RVA`).
2. Tích hợp hệ thống ghi log chi tiết ra file `Modloader/logs/mirv_extended.log` (ghi thời điểm khởi tạo DLL, kết quả đọc `mirv.json`, trạng thái gắn hook thành công/thất bại, và mỗi lần kích hoạt tách đầu đạn MIRV).
3. Đảm bảo không làm rò rỉ bộ nhớ hoặc gây xung đột luồng trong vòng lặp combat của game.

---

### Giai đoạn 4: Biên dịch tự động bằng Toolchain Visual Studio 2026 & Tạo file mẫu
1. Mở Terminal, kích hoạt môi trường biên dịch x64 của Visual Studio 2026 và build bản Release bằng chuỗi lệnh sau:
   ```cmd
   call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
   cmake -B out/build/x64-release -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build out/build/x64-release
   ```
2. Nếu có lỗi biên dịch C++ hoặc linker, tự động đọc log lỗi, sửa lại code và build lại cho đến khi xuất ra file `out\build\x64-release\mirv_extended.dll` thành công.
3. Tạo sẵn file cấu hình mẫu `mirv.json` trong thư mục project để tôi copy vào `F:\SteamLibrary\steamapps\common\HighFleet\Modloader\config\`.
