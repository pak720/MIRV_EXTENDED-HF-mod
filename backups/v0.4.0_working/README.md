# HighFleet MIRV Extended (`mirv_extended.dll`)

Native C++20 DLL mod for **HighFleet (Steam v1.163)** implementing true **Strategic MIRV (1 → N)** missile behavior.

> **Trạng thái kiểm thử hiện tại (`v0.4.0`):** Đã hoạt động ổn định với cơ chế MIRV 1 → 4, khóa mục tiêu độc lập từng tàu, giãn đội hình chống nổ sớm, bổ nhào từ đỉnh màn hình, và buff máu/tốc độ lao xuống. Đã sao lưu bản ổn định tại `backups/v0.4.0_working/`.

---

## Tính năng chính (Features)

1. **Cơ chế MIRV Chiến Lược (1 → N):**
   - Trên bản đồ chiến lược (Strategic Map), phóng **1 quả** tên lửa mang (`carrier_oid`, mặc định `MDL_R3_MIRV_SILO`) chỉ tiêu tốn 1 quả và hiển thị đúng 1 biểu tượng đang bay.
   - Khi tên lửa tiếp cận mục tiêu và chuyển vào màn không kích (`Missile.seria`) hoặc màn máy bay đánh chặn (`CraftsVsMissile.seria`), mod tự động nhân số lượng tên lửa lên `warhead_count` (mặc định **4 quả**).
2. **Đầu đạn con thực thụ (Real Submunition Missiles):**
   - Trong lúc vòng lặp gốc của game sinh các quả tên lửa vào chiến trường, mod tự động thay thế `m_oid` sang `submunition_oid` (mặc định `MDL_NUKE_04`).
   - Toàn bộ đầu đạn con đều là **tên lửa thật do engine game tạo ra**: có thân tên lửa, vệt khói, vật lý Box2D, dẫn đường tự động, có thể bị phòng không/máy bay bắn hạ, nổ hạt nhân thật, và giữ scene mở cho đến khi tất cả đầu đạn chạm mục tiêu hoặc bị tiêu diệt.
3. **Khóa mục tiêu độc lập cho từng đầu đạn (Independent Per-Warhead Targeting):**
   - Trong game gốc, toàn bộ tên lửa cùng đợt không kích đều nhắm chung vào 1 tàu có `combat_value` cao nhất.
   - Với `independent_targeting: true`, mod hook `AssignMissileTargetAndLogic` (`RVA 0x263700`), đọc danh sách toàn bộ tàu địch còn sống trong hạm đội phòng thủ (`DefendingShipsVec`, `RVA 0x3FAA5D8`), sắp xếp theo giá trị chiến đấu giảm dần rồi **phân bổ vòng tròn (round-robin)** mỗi đầu đạn khóa 1 tàu địch riêng biệt thông qua `Link::SetTarget` (`RVA 0x194DE0`).
   - Ví dụ: gặp hạm đội 4 tàu → 4 đầu đạn chia nhau homing vào 4 tàu khác nhau; gặp hạm đội 2 tàu → mỗi tàu nhận 2 đầu đạn.
4. **Bổ nhào từ đỉnh màn hình & Giãn đội hình chống tự nổ sớm (`v0.4.0`):**
   - **Khắc phục lỗi nổ sớm / nổ dây chuyền:** Game gốc spawn tất cả tên lửa cùng lúc trên cùng một tọa độ `X` trong dải `Y` hẹp, khiến đầu đạn va chạm nhau hoặc bị sóng xung kích hạt nhân của quả đi trước phá hủy. Mod gọi `Body::SetPosition` (`RVA 0x521F0`) để tách giãn khoảng cách an toàn cho từng đầu đạn (áp dụng cho cả scene không kích tàu lẫn scene máy bay đánh chặn `InitCraftsVsMissileScene`).
   - **Bổ nhào kiểu tên lửa đạn đạo (`top_down_attack: true`):** Các đầu đạn được đặt phía trên đỉnh màn hình (`y = -top_down_altitude`, lùi tầng cao dần theo `salvo_spacing_x`), rải đều theo chiều ngang phía trên hạm đội địch và xoay mũi dốc xuống qua `Body::SetAngle` (`RVA 0x51850`).
   - Riêng scene máy bay đánh chặn (`InitCraftsVsMissileScene`) giữ hướng bay ngang giãn đội hình để khớp quỹ đạo của máy bay đánh chặn.
5. **Buff máu & tốc độ lao xuống cho riêng đầu đạn MIRV (`v0.4.0`):**
   - **Tăng độ bền (`warhead_health`, mặc định `80.0`):** Ghi đè `Body::m_health` (`+0x2C8`) và `Body::m_health_max` (`+0x2CC`) lên `80` (gấp 8 lần mức `10` gốc của `MDL_NUKE_04`), tránh bị nổ vặt do mảnh đạn/phòng không nhẹ mà không làm thay đổi tên lửa thường của game.
   - **Tốc độ lao siêu thanh tức thì (`warhead_dive_speed`, mặc định `3600.0`):** Gọi `Body::SetVelocity` (`RVA 0x51E20`) dọc theo hướng mũi ngay khi spawn, giúp đầu đạn lao thẳng xuống ở vận tốc cao ngay lập tức mà không mất 2 giây gia tốc từ `0`.
6. **Cấu hình động qua JSON (`Modloader/config/mirv.json`):**
   - Tự động tạo file cấu hình mặc định nếu chưa tồn tại.
   - Cho phép chỉnh mọi thông số (`enabled`, `carrier_oid`/`carrier_oids`, `submunition_oid`, `warhead_count`, `independent_targeting`, `top_down_attack`, `top_down_altitude`, `salvo_spacing_x`, `warhead_health`, `warhead_dive_speed`) mà không cần biên dịch lại DLL.
7. **Đóng gói độc lập & An toàn bộ nhớ:**
   - Biên dịch bản Release x64 liên kết tĩnh (`x64-windows-static` + `/MT`) — chỉ cần duy nhất 1 file `mirv_extended.dll`, không cần DLL phụ thuộc ngoài.
   - Tự động chờ SteamStub giải mã xong `.text` trước khi gắn hook.
   - Toàn bộ thao tác đọc/ghi bộ nhớ game được bọc SEH (`__try / __except`).
   - Ghi log chi tiết ra `Modloader/logs/mirv_extended.log` (tự động xóa log cũ mỗi lần mở game).

---

## Cập nhật phiên bản (Changelog)

### `v0.4.0` — Top-Down Ballistic Reentry, Staggered Formation & Warhead Buffs
- **Sửa lỗi đầu đạn nổ quá sớm:** Tách giãn vị trí spawn từng đầu đạn qua `Body::SetPosition` (`RVA 0x521F0`) cho cả `InitMissileStrikeScene` và `InitCraftsVsMissileScene`, loại bỏ va chạm giữa các đầu đạn và hiệu ứng nổ dây chuyền do sóng xung kích hạt nhân.
- **Thêm chế độ bổ nhào từ đỉnh màn hình (`top_down_attack`):** Rải đều các đầu đạn phía trên mép trên màn hình (`top_down_altitude`, `salvo_spacing_x`) và xoay mũi dốc xuống qua `Body::SetAngle` (`RVA 0x51850`, hướng tiến `(+sin(a), -cos(a))`).
- **Buff riêng đầu đạn MIRV:** Tăng máu (`warhead_health: 80.0` tại `Body + 0x2C8 / +0x2CC`) và đặt vận tốc lao xuống tức thì (`warhead_dive_speed: 3600.0` qua `Body::SetVelocity`, `RVA 0x51E20`).
- Đã sao lưu bản `v0.4.0` ổn định vào `backups/v0.4.0_working/` để có thể fallback bất cứ lúc nào.

### `v0.3.0` — Independent Per-Warhead Targeting
- **Thêm tính năng khóa mục tiêu riêng cho từng đầu đạn:** Hook `AssignMissileTargetAndLogic` (`RVA 0x263700`), gọi `IsShipAlive` (`RVA 0x73450`) và `Link::SetTarget` (`RVA 0x194DE0`) để chia đều các đầu đạn homing vào từng tàu địch khác nhau trong hạm đội.
- Thêm tùy chọn `"independent_targeting": true` trong `mirv.json`.
- Đã sao lưu bản `v0.2.0` ổn định vào `backups/v0.2.0_working/` để có thể fallback bất cứ lúc nào.

### `v0.2.0` — Strategic 1→N Rewrite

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
| `AssignMissileTargetAndLogic` | `0x263700` | `void __fastcall(void*, void*)` | Gán mục tiêu riêng biệt (`Body + 0x490`) cho từng đầu đạn trong hạm đội địch |

### Hàm nội bộ được gọi & Địa chỉ toàn cục / Offset Struct
| Tên | Địa chỉ / Offset | Kiểu | Mô tả |
|---|---|---|---|
| `Body::SetPosition` | RVA `0x521F0` | `void __fastcall(void*, float, float)` | Đặt tọa độ `(x, y)` cho `Body` và đồng bộ transform Box2D |
| `Body::SetVelocity` | RVA `0x51E20` | `void __fastcall(void*, float, float)` | Đặt vận tốc `(vx, vy)` cho `Body` và đánh thức `b2Body` |
| `Body::SetAngle` | RVA `0x51850` | `void __fastcall(void*, float)` | Xoay góc mũi tên lửa (`0` = lên, `±π/2` = ngang, `π` = bổ nhào thẳng xuống) |
| `Link::SetTarget` | RVA `0x194DE0` | `void __fastcall(void*, void*)` | Gắn `Link` mục tiêu chuẩn của engine (tự quản lý `registered_links`, tránh dangling pointer) |
| `IsShipAlive` | RVA `0x73450` | `bool __fastcall(void*)` | Kiểm tra tàu địch trong danh sách phòng thủ còn sống / hợp lệ |
| `StrikeFromRight` | RVA `0x3C2B69` | `uint8_t` | Hướng tấn công vào scene (`0` = trái `-1500`, `1` = phải `+1500`) |
| `IncomingMissilesVec` | RVA `0x3A159C0` | `std::vector<Link>` | Danh sách tên lửa chiến lược đang lao tới (`begin` tại `+0x00`, `end` tại `+0x08`) |
| `DefendingShipsVec` | RVA `0x3FAA5D8` | `std::vector<Link>` | Danh sách tàu địch phòng thủ trong tactical strike scene (`stride = 0x18`, `Creature*` tại `+0x08`) |
| `Body::x` / `Body::y` | `+0x128` / `+0x12C` | `float` | Tọa độ hiện tại của `Body` trong tactical scene |
| `Body::angle` | `+0x138` | `float` | Góc mũi hiện tại của `Body` (radian) |
| `Body::m_health` / `m_health_max` | `+0x2C8` / `+0x2CC` | `float` | Máu hiện tại và máu tối đa của đầu đạn |
| `Body::projectile_link_1` | `+0x490` | `Link` | Liên kết tới tàu mục tiêu mà tên lửa đang homing |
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
       "warhead_count": 4,
       "independent_targeting": true,
       "top_down_attack": true,
       "top_down_altitude": 1400.0,
       "salvo_spacing_x": 450.0,
       "warhead_health": 80.0,
       "warhead_dive_speed": 3600.0
   }
   ```
   - `submunition_oid`: Để chuỗi rỗng `""` nếu muốn sinh `warhead_count` bản sao của chính `carrier_oid`.
   - `carrier_oids`: Có thể dùng mảng `["MDL_R3_MIRV_SILO", "..."]` nếu muốn áp dụng cho nhiều loại tên lửa mang.
   - `independent_targeting`: `true` để chia đều các đầu đạn khóa từng tàu địch khác nhau.
   - `top_down_attack`: `true` để bổ nhào từ đỉnh màn hình; `false` để bay ngang từ 2 bên hông.
   - `top_down_altitude`: Độ cao xuất phát phía trên đỉnh màn hình (`1050`–`4000`, mặc định `1400.0`).
   - `salvo_spacing_x`: Khoảng giãn cách giữa các đầu đạn (`0`–`2000`, mặc định `450.0`).
   - `warhead_health`: Máu đầu đạn MIRV (`0` = giữ nguyên mặc định game, tối đa `10000`, mặc định `80.0`).
   - `warhead_dive_speed`: Vận tốc lao xuống ban đầu (`0` = giữ nguyên mặc định game, tối đa `15000`, mặc định `3600.0`).

---

## Phiên bản Sao lưu (Fallback Backups)

| Phiên bản | Thư mục | Mô tả |
|---|---|---|
| `v0.4.0` | `backups/v0.4.0_working/` | MIRV 1→N + Independent Targeting + Top-Down Reentry + Staggered Formation + Health/Speed Buffs |
| `v0.2.0` | `backups/v0.2.0_working/` | MIRV 1→N cơ bản (chưa có independent targeting & top-down) |

---

## Hạng mục cần test sâu thêm (Pending Deep Testing)

- [ ] Test trường hợp máy bay địch đánh chặn tên lửa MIRV (`InitCraftsVsMissileScene`).
- [ ] Test phóng nhiều quả MIRV nối tiếp nhau vào cùng một hạm đội địch.
- [ ] Test khi `warhead_count` lớn hơn (`6`–`8` đầu đạn) về hiệu năng và phân bố độ cao spawn.
- [ ] Test tương thích song song khi bật đầy đủ `ammo_extended.dll` và `ShipworksExtended.dll` trong chiến dịch dài.
- [ ] Test trường hợp tên lửa địch (AI) phóng cùng `carrier_oid` (nếu AI có sử dụng).
