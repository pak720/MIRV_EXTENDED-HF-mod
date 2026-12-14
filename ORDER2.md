Hãy hoạt động như một kỹ sư Reverse Engineering và C++ Game Modding tự hành (Autonomous Agent). Nhiệm vụ của bạn là tự động thực hiện toàn bộ quy trình khép kín từ phân tích `Highfleet.exe` trên Ghidra 12.2 (qua GhidraMCP), viết mã nguồn C++20 (`MinHook` + `nlohmann-json`), biên dịch bằng trình biên dịch Visual Studio 2026 và xuất file `mirv_extended.dll` hoàn chỉnh vào thư mục Modloader của game.

**CHẾ ĐỘ TỰ HÀNH (NO-STOP):** Không dừng lại hỏi ý kiến giữa chừng. Hãy tự suy luận, tự kiểm chứng dữ liệu qua GhidraMCP và tự sửa lỗi biên dịch cho đến khi xuất ra file `.dll` thành công.

---

### Thông Số Môi Trường Thực Tế
- **Workspace C++ hiện tại:** `D:\MY_SIDE_PROJ\MY_SIDE_PROJ\HighfleetMIRV` (đã có `CMakeLists.txt`, `vcpkg.json`, `dllmain.cpp`).
- **Chương trình đang mở trong Ghidra:** `F:\SteamLibrary\steamapps\common\HighFleet\Highfleet.exe` (`x86:LE:64:default`, Image Base `0x140000000`).
- **Thư mục đích cài Mod:**
  - File DLL: `F:\SteamLibrary\steamapps\common\HighFleet\Modloader\mods\mirv_extended.dll`
  - File Config: `F:\SteamLibrary\steamapps\common\HighFleet\Modloader\config\mirv.json`
- **Compiler Visual Studio 2026:** `C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat`

---

### Quy Trình Tự Động 4 Bước Bắt Buộc

#### Bước 1: Tự Động Dịch Ngược & Kiểm Chứng Offset Trên Ghidra
1. Dùng `GhidraMCP` tìm chuỗi `"m_missile_explosive_cluster"` (khoảng `0x140373370`) và `"m_missile_fuze_type"`.
2. Quét bộ nhớ dạng Little Endian 64-bit trỏ tới địa chỉ các chuỗi trên (ví dụ `70 33 37 40 01 00 00 00`) để tìm bảng ánh xạ thuộc tính `.seria` và hàm nạp dữ liệu vào object tên lửa.
3. Đọc mã giả (Decompile) của hàm nạp dữ liệu và các hàm xử lý vật lý/chiến đấu sử dụng các offset đó để xác định chính xác:
   - Offset của `m_oid` (lưu ý `std::string` của MSVC x64 có Small String Optimization 16 bytes — kiểm tra kỹ cách game đọc chuỗi này để không đọc nhầm con trỏ).
   - Offset của tọa độ `(x, y)`, vector vận tốc `(vx, vy)`, phe/chủ sở hữu (`faction`/`owner`), và cờ trạng thái sống/hủy của tên lửa.
   - **Hàm Mục Tiêu 1:** Hàm cập nhật bay / kiểm tra va chạm / kích nổ của tên lửa trong màn chơi chiến đấu (`Tactical Combat`).
   - **Hàm Mục Tiêu 2:** Hàm khởi tạo / sinh tên lửa mới (`SpawnMissile`) trong trận đánh.
4. **Tự kiểm chứng (Self-Audit):** Trước khi chuyển sang Bước 2, hãy kiểm tra lại mã giả Assembly/Decompile của cả 2 hàm trên để đảm bảo đúng calling convention (`__fastcall`), đúng số lượng tham số và không nhầm với logic bản đồ chiến lược (Strategic Map). Đổi tên các hàm trên Ghidra cho rõ ràng.

#### Bước 2: Viết Code C++20 An Toàn Tuyệt Đối Vào `dllmain.cpp`
1. Cập nhật `D:\MY_SIDE_PROJ\MY_SIDE_PROJ\HighfleetMIRV\dllmain.cpp` sử dụng `MinHook`:
   - Tính địa chỉ runtime động qua `(uintptr_t)GetModuleHandleA(nullptr) + RVA`.
   - Đọc cấu hình từ `Modloader/config/mirv.json` (tự tạo file mặc định nếu chưa tồn tại với các trường: `enabled: true`, `carrier_oid: "MDL_R3_MIRV_SILO"`, `submunition_oid: "MDL_NUKE_04"`, `warhead_count: 4`, `spread_angle_deg: 25.0`, `split_distance: 650.0`).
2. **Logic Tách Đầu Đạn MIRV:**
   - Trong hàm hook `Missile::Update`, chỉ xử lý trên luồng chính của trận đánh.
   - Kiểm tra an toàn chuỗi `m_oid` bằng hàm helper đọc `MSVC std::string` chuẩn xác. Nếu khớp `carrier_oid` và khoảng cách tới mục tiêu (hoặc điều kiện ngòi nổ) đạt `split_distance`:
     - Chống đệ quy vô tận (đảm bảo đầu đạn con sinh ra không kích hoạt tách thêm lần nữa).
     - Gọi `SpawnMissile` nội bộ `warhead_count` lần tại tọa độ hiện tại của tên lửa mẹ, giữ nguyên `faction`/`owner`, xoay vector vận tốc `(vx, vy)` tản đều hình quạt theo góc `spread_angle_deg`.
     - Vô hiệu hóa / hủy tên lửa mẹ sạch sẽ mà không kích nổ tại điểm tách.
3. **Bọc bảo vệ chống Crash & Ghi Log:**
   - Bọc phần đọc bộ nhớ game bằng SEH (`__try / __except`) hoặc kiểm tra con trỏ hợp lệ (`IsBadReadPtr` / kiểm tra null) để tránh văng game.
   - Ghi log chi tiết mọi bước (khởi tạo, gắn hook RVA nào, đọc JSON, sự kiện tách đầu đạn) vào `Modloader/logs/mirv_extended.log`.

#### Bước 3: Tự Động Biên Dịch & Tự Sửa Lỗi (Build Loop)
1. Mở Terminal, kích hoạt môi trường Visual Studio 2026 và chạy CMake build bản Release:
   ```cmd
   call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
   cmake -B out/build/x64-release -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build out/build/x64-release
   ```
2. Nếu trình biên dịch báo bất kỳ lỗi cú pháp, thiếu header hay lỗi linker nào: tự đọc log lỗi, sửa `dllmain.cpp` (hoặc `CMakeLists.txt`) và chạy lại lệnh build cho đến khi xuất ra `out\build\x64-release\mirv_extended.dll` với exit code `0`.

#### Bước 4: Triển Khai Tự Động Vào Thư Mục Game & Báo Cáo
1. Tự động copy file `out\build\x64-release\mirv_extended.dll` sang `F:\SteamLibrary\steamapps\common\HighFleet\Modloader\mods\mirv_extended.dll`.
2. Tự động tạo file cấu hình `F:\SteamLibrary\steamapps\common\HighFleet\Modloader\config\mirv.json`.
3. Xuất một bản tóm tắt ngắn gọn cuối cùng gồm: các địa chỉ RVA đã hook, sơ đồ struct offset đã dùng, và xác nhận file `.dll` đã nằm sẵn trong thư mục `Modloader\mods\`.
