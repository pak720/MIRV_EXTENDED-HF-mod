# HighFleet MIRV Extended (`mirv_extended.dll`)

Native C++20 DLL mod for **HighFleet (Steam v1.163)** implementing true **Strategic MIRV (1 → N)** missile behavior.

> **Trạng thái kiểm thử hiện tại:** Đã hoạt động bình thường trong **initial test** (phóng 1 tên lửa trên bản đồ chiến lược và bung thành 4 quả tên lửa trong scene không kích). **Chưa test sâu hơn** các trường hợp biên (nhiều loạt bắn cùng lúc, máy bay đánh chặn, chiến dịch dài, tương thích đồng thời với nhiều mod khác).

---

## Tính năng chính (Features)

1. **Cơ chế MIRV Chiến Lược (1 → N):**
   - Trên bản đồ chiến lược (Strategic Map), phóng **1 quả** tên lửa mang (`carrier_oid`, mặc định `MDL_R3_MIRV_SILO`) chỉ tiêu tốn 1 quả và hiển thị đúng 1 biểu tượng đang bay.
   - Khi tên lửa tiếp cận mục tiêu và chuyển vào màn không kích (`Missile.seria`) hoặc màn máy bay đánh chặn (`CraftsVsMissile.seria`), mod tự động nhân số lượng tên lửa lên `warhead_count` (mặc định **4 quả**).
2. **Đầu đạn con thực thụ (Real Submunition Missiles):**
   - Trong lúc vòng lặp gốc của game sinh các quả tên lửa vào chiến trường, mod tự động thay thế `m_oid` sang `submunition_oid` (mặc định `MDL_NUKE_04`).
   - Toàn bộ đầu đạn con đều là **tên lửa thật do engine game tạo ra**: có thân tên lửa, vệt khói, vật lý Box2D, dẫn đường tự động, có thể bị phòng không/máy bay bắn hạ, nổ hạt nhân thật, và giữ scene mở cho đến khi tất cả đầu đạn chạm mục tiêu hoặc bị tiêu diệt.
3. **Cấu hình động qua JSON (`Modloader/config/mirv.json`):**
   - Tự động tạo file cấu hình mặc định nếu chưa tồn tại.
   - Hỗ trợ chỉnh `enabled`, `carrier_oid` (hoặc danh sách `carrier_oids`), `submunition_oid`, và `warhead_count` (từ `1` đến `32`) mà không cần biên dịch lại DLL.
4. **Đóng gói độc lập & An toàn bộ nhớ:**
   - Biên dịch bản Release x64 liên kết tĩnh (`x64-windows-static` + `/MT`) — chỉ cần duy nhất 1 file `mirv_extended.dll`, không cần DLL phụ thuộc ngoài.
   - Tự động chờ SteamStub giải mã xong `.text` trước khi gắn hook.
   - Toàn bộ thao tác đọc/ghi bộ nhớ game được bọc SEH (`__try / __except`).
   - Ghi log chi tiết ra `Modloader/logs/mirv_extended.log` (tự động xóa log cũ mỗi lần mở game).

---

## Cập nhật phiên bản hiện tại (Changelog — v0.2.0 / Strategic 1→N Rewrite)

### Thay đổi kiến trúc so với bản thử nghiệm đầu (`v0.1.x` — `logic 150` shrapnel)
- **Loại bỏ cơ chế tách mảnh `logic 150`:** Bản thử nghiệm cũ dùng hook tách mảnh shrapnel (`0x33E77` / `0x33F80` / `0x348A8`) gặp 3 hạn chế của engine: mảnh đạn quá nhỏ không giống tên lửa, scene không kích tự đóng ngay sau khi tên lửa mẹ bị hủy, và ngòi nổ airburst (`m_missile_fuze_type=1`) của silo mẹ dễ kích nổ sớm trên cao.
- **Chuyển sang hook trực tiếp vòng lặp khởi tạo scene không kích:** Sau khi dịch ngược bản `Highfleet.exe` v1.163 trên Ghidra, mod sử dụng đúng 3 entry-point MinHook sạch sẽ, không còn dùng mid-function assembly trampoline và không xung đột với `ammo_extended.dll`.

---

## Chi tiết kỹ thuật (Steam v1.163 — Image Base `0x140000000`)

### Các hàm đã Hook (MinHook)
| Tên hàm | RVA | Chữ ký | Mục đích |
|---|---|---|---|
| `InitMissileStrikeScene` | `0x2D45C0` | `void __fastcall(void)` | Nhân `m_count` của tên lửa chiến lược khi vào scene tàu địch đánh chặn (`Missile.seria`) |
| `InitCraftsVsMissileScene` | `0x2D0D20` | `void __fastcall(void)` | Nhân `m_count` của tên lửa chiến lược khi vào scene máy bay đánh chặn (`CraftsVsMissile.seria`) |
| `DefinePartEx` | `0x21B190` | `void* __fastcall(void*, const char*, void*, int)` | Hoán đổi `carrier_oid` → `submunition_oid` trong lúc sinh đầu đạn MIRV |

### Địa chỉ toàn cục & Offset Struct
| Tên | Địa chỉ / Offset | Kiểu | Mô tả |
|---|---|---|---|
| `IncomingMissilesVec` | RVA `0x3A159C0` | `std::vector<Link>` | Danh sách tên lửa chiến lược đang lao tới (`begin` tại `+0x00`, `end` tại `+0x08`) |
| `Link::target` | `+0x08` | `Missile*` | Con trỏ tới đối tượng tên lửa chiến lược |
| `Missile::m_count` | `+0x248` | `int32_t` | Số lượng tên lửa sẽ spawn vào tactical scene (game tự đặt về `0` sau khi spawn xong) |
| `Missile::m_oid` | `+0x2B8` | `EscadraString` | Chuỗi định danh tên lửa theo layout MSVC `std::string` (`len` ở `+0x10`, `cap` ở `+0x18`, heap nếu `cap > 15`) |

---

## Cài đặt & Cấu hình

1. Chép `mirv_extended.dll` vào:
   ```text
   <HighFleet>\Modloader\mods\mirv_extended.dll
   ```
2. Chép `mirv.json` vào:
   ```text
   <HighFleet>\Modloader\config\mirv.json
   ```
3. Ví dụ cấu hình `mirv.json`:
   ```json
   {
       "enabled": true,
       "carrier_oid": "MDL_R3_MIRV_SILO",
       "submunition_oid": "MDL_NUKE_04",
       "warhead_count": 4
   }
   ```
   - Để `submunition_oid` là chuỗi rỗng `""` nếu muốn sinh `warhead_count` bản sao của chính `carrier_oid` thay vì đổi sang `MDL_NUKE_04`.
   - Có thể dùng mảng `"carrier_oids": ["MDL_R3_MIRV_SILO", "..."]` nếu muốn áp dụng cho nhiều loại tên lửa mang.

---

## Hạng mục cần test sâu thêm (Pending Deep Testing)

- [ ] Test trường hợp máy bay địch đánh chặn tên lửa MIRV (`InitCraftsVsMissileScene`).
- [ ] Test phóng nhiều quả MIRV nối tiếp nhau vào cùng một hạm đội địch.
- [ ] Test khi `warhead_count` lớn hơn (`6`–`8` đầu đạn) về hiệu năng và phân bố độ cao spawn.
- [ ] Test tương thích song song khi bật đầy đủ `ammo_extended.dll` và `ShipworksExtended.dll` trong chiến dịch dài.
- [ ] Test trường hợp tên lửa địch (AI) phóng cùng `carrier_oid` (nếu AI có sử dụng).
