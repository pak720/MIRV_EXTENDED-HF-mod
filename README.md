# HighFleet MIRV Extended (`mirv_extended.dll`)

Native C++20 DLL mod for **HighFleet (Steam v1.163)** implementing true **Strategic MIRV (1 → N)** missile behavior.

> **Trạng thái kiểm thử hiện tại (`v0.9.0`):** Đã kiểm thử thực tế thành công đầy đủ **12/12 hook** — hỗ trợ đồng thời 2 biến thể MIRV độc lập qua mảng `variants`: **Nuclear MIRV (`MDL_R3_MIRV_SILO` → 6× `MDL_NUKE_04`, 4 quả nhắm thẳng từng tàu + 2 quả bọc sườn trái/phải `x = ±1250`, bổ nhào siêu thanh `3600 u/s`, sóng xung kích + EMP `1000 km`)** và **Conventional MIRV (`MDL_R3_MIRV_CONV_SILO` → 6× `MDL_MIRV_X32_CONV`, chế độ ngắm laser dọc `manual_aim` `20000 u/s` + HUD `Warheads: X` + nút `AUTO` tự động dò tâm khung vàng và phóng từng quả)**, cùng **khung vuông vàng highlight toàn bộ mục tiêu còn sống trong strike scene** (dùng `GetNodeScreenPos` `0x48B10` ngay trong `HUD::Render`) và cơ chế phá trần tốc độ Box2D (`2000 u/s`) kèm Bullet CCD không xuyên tàu. Đã sao lưu bản ổn định tại `backups/v0.9.0_working/`.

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
4. **Bổ nhào từ đỉnh màn hình ngay trên từng tàu mục tiêu & Đổ bộ đồng loạt (`v0.4.0` → `v0.5.0`):**
   - **Spawn thẳng phía trên tàu mục tiêu (`spawn_above_target: true`):** Đọc tâm `(shipX, shipY)` thực tế từ vector linh kiện `Creature + 0x1330`, đặt từng đầu đạn ngay phía trên tàu được phân công ở độ cao `min(-top_down_altitude, shipY - top_down_altitude)` và xoay mũi bổ nhào thẳng đứng (`angle = π`) qua `Body::SetAngle` (`RVA 0x51850`).
   - **Giãn đội hình đồng loạt thông minh:** Các tàu đứng tách biệt (`|Δx| >= 220`) sẽ bị đầu đạn lao xuống **đồng loạt cùng lúc**; chỉ khi nhiều đầu đạn cùng khóa 1 tàu (hoặc 2 tàu gần như sát nhau) mới tự động nâng tầng cao `>= 1200` đơn vị kèm lệch ngang `±40` để tránh va chạm và sóng xung kích hạt nhân.
   - **Chặn triệt để lỗi nổ sớm trên cao (`[MIRV-GUARD]`):** Hook `Body::OnDestroy` (`RVA 0x23AC0`) để chặn bẫy airburst chỉ xét trục `X` của game gốc (`callerRVA = 0x3816A`: `|missile.x - targetShip.x| < 150`) khi đầu đạn vẫn còn cách mục tiêu `> 300` đơn vị theo khoảng cách 2D thực tế.
   - Riêng scene máy bay đánh chặn (`InitCraftsVsMissileScene`) giữ hướng bay ngang giãn đội hình để khớp quỹ đạo của máy bay đánh chặn.
5. **Buff máu & tốc độ lao xuống cho riêng đầu đạn MIRV (`v0.4.0` → `v0.5.0`):**
   - **Tăng độ bền thực sự (`warhead_health`, mặc định `80.0`):** Ghi đè `Body::m_health` (`+0x2C8`) / `Body::m_health_max` (`+0x2CC`) đồng thời hook `Body::SetHealth` (`RVA 0x51DE0`) để chặn lệnh reset máu về `10.0` của `case 10:` tại tick 0 (`callerRVA = 0x3840D`).
   - **Tốc độ lao siêu thanh tức thì (`warhead_dive_speed`, mặc định `3600.0`):** Gọi `Body::SetVelocity` (`RVA 0x51E20`) dọc theo hướng mũi ngay khi spawn, giúp đầu đạn lao thẳng xuống ở vận tốc cao ngay lập tức mà không mất 2 giây gia tốc từ `0`.
6. **Sóng xung kích & EMP chiến lược độc quyền cho MIRV + Kéo dài `strikeScene` (`v0.6.0`):**
   - **Bán kính sóng chiến lược tùy chỉnh (`strategic_blast_radius_km`, mặc định `1000.0` km):** Hook `CreateStrategicExplosion` (`RVA 0xF11B0`), tính lại `Missile::m_explosive` (`+0x2F0`) theo công thức $E = 70 \times (R_{\text{km}} / 0.7)^3$ **chỉ áp dụng khi `m_oid` khớp `carrier_oid`** (không ảnh hưởng tên lửa hạt nhân thường).
   - **Vòng tròn đỏ sáng rõ suốt toàn dải (`HookExplosionRender`, `RVA 0x104BF0`):** Giữ alpha vòng sóng đỏ giảm tuyến tính mượt từ `100%` → `15%` tới tận mép `1000 km` thay vì mờ tàng hình ở ~`200 km`, và khôi phục `intensity` thật ngay sau khi vẽ.
   - **Thời lượng EMP cân bằng cho cả địch lẫn người chơi (`emp_max_hours`, mặc định `4.0` giờ):** Hook `CalcEmpStrength` (`RVA 0x2123E0`) lọc chính xác theo return address `0x1162D1` (chỉ nhánh EMP trong `Explosion::Update`, không chạm vào sát thương vật lý phá tàu tại `0xE6B75`), tạo hiệu ứng tắt radar & nhiễu EMP giảm mượt từ `4.0h` sát tâm về `0.8h` ở mép `1000 km` trong khi tàu địch vẫn ăn trọn sát thương hạt nhân (`999.0`).
   - **Ghi log đánh giá thiệt hại chiến lược (`[MIRV-BDA]`):** Hook `ApplyNukeFleet` (`RVA 0xF0CC0`) ghi lại chính xác tên hạm đội, khoảng cách tới tâm nổ, và số tàu trước/sau khi sóng nổ quét qua (`X -> Y ship(s), Z DESTROYED, Y SURVIVED`).
   - **Kéo dài màn không kích (`strike_scene_extra_sec`, mặc định `2.0` giây):** Hook `UpdateMissileStrikeScene` (`RVA 0x2D4330`) giữ scene mở cho đến khi toàn bộ đầu đạn trong `ActiveStrikeMissilesVec` (`RVA 0x7FC73D8`) đã nổ hết, sau đó nán lại thêm `2.0s` (giới hạn an toàn tối đa `12s`).
7. **Biến thể Conventional MIRV (`MDL_R3_MIRV_CONV_SILO`) & Chế độ ngắm thủ công `manual_aim` (`v0.8.0`):**
   - **Linh kiện & đầu đạn tách biệt hoàn toàn:** Thêm silo riêng `MDL_R3_MIRV_CONV_SILO` (dùng chung sprite `nuke_r3_mirv`, giá `5000`, thêm vào `OL.seria`, `parts.seria`, `Shipworks.json`) và đầu đạn con riêng `MDL_MIRV_X32_CONV` (`explosive = 1900`, `ap = 180`), không làm thay đổi `MDL_NUKE_X32_CONV` gốc của game.
   - **Ngắm laser thẳng đứng & Bấm chuột phóng từng quả (`entry_mode: "manual_aim"`):** Hook `HUD::Render` (`RVA 0x29A7D0`) để vẽ tia laser dọc từ mép trên màn hình xuống đất (lõi trắng `0.6px` + viền sáng xanh `1.8px` + tâm ngắm chữ thập) bám theo con trỏ ảo nội bộ của game (`DAT_1403C0D40` qua `GetNodeScreenPos` `0x48B10` + `ScreenToWorld` `0x1A8670`). Bấm chuột trái để phóng lần lượt từng đầu đạn lao thẳng đứng xuống mục tiêu (`logic = 0`, tự nạp `explosive/ap/blastType = 1`), scene tự giữ mở đến khi bắn hết và mọi đầu đạn nổ xong + `strike_scene_extra_sec`.
   - **HUD đếm đầu đạn góc trên trái (`Warheads: X`), nút `AUTO` & Khung vuông vàng highlight mục tiêu (`v0.8.1` → `v0.9.0`):** Vẽ trực tiếp bên trong `HUD::Render` (`RVA 0x29A7D0`) bảng `Warheads: X` bằng font native (`vcr_21` / `dinpro_*`), nút bấm **`AUTO`** (`AUTO` ↔ `AUTO: ON`) ngay phía dưới và khung vuông màu vàng sáng `52×52 px` (`#FFF070`) bám chính xác từng tàu địch còn sống qua `GetNodeScreenPos` (`RVA 0x48B10`) trong cả strike scene Nuclear MIRV lẫn CONV MIRV. Khi bật `AUTO`, tia laser chuyển xanh lục, trượt mượt (`3200 u/s`) tới đúng tâm từng khung vàng, khóa `90ms`, tự phóng 1 quả rồi chờ `480ms` xác nhận tàu chết trước khi chuyển mục tiêu tiếp theo; nếu địch đã chết hết thì bắn nốt warheads dư ngẫu nhiên trong `[-1400, +1400]` rồi tự thoát scene.
   - **Cơ chế phá trần tốc độ Box2D (`2000 u/s` → `5000`–`20000 u/s`) cho cả 2 loại MIRV:** Vượt giới hạn cứng `100 m/s` (`2000 u/s`) của Box2D bằng cách cập nhật vị trí siêu thanh ở vùng không trung (`y < -150`) rồi bàn giao cho Box2D Bullet CCD (`e_bulletFlag = 0x0008`) khi vào vùng tàu (`y >= -150`) để nổ chuẩn xác không bị xuyên vỏ tàu.
8. **Cấu hình động đa biến thể qua JSON (`Modloader/config/mirv.json`):**
   - Tự động tạo file cấu hình mặc định nếu chưa tồn tại.
   - Hỗ trợ mảng `variants` cấu hình độc lập cho từng loại tên lửa mang (`carrier_oid`, `submunition_oid`, `warhead_count`, `strategic_blast_radius_km`, `warhead_dive_speed`, `vertical_stagger`, `spawn_above_target`, `entry_mode`, `interval_sec`) mà không cần biên dịch lại DLL.
9. **Đóng gói độc lập & An toàn bộ nhớ:**
   - Biên dịch bản Release x64 liên kết tĩnh (`x64-windows-static` + `/MT`) — chỉ cần duy nhất 1 file `mirv_extended.dll`, không cần DLL phụ thuộc ngoài.
   - Tự động chờ SteamStub giải mã xong `.text` trước khi gắn hook.
   - Toàn bộ thao tác đọc/ghi bộ nhớ game được bọc SEH (`__try / __except`).
   - Ghi log chi tiết ra `Modloader/logs/mirv_extended.log` (tự động xóa log cũ mỗi lần mở game).

---

## Cập nhật phiên bản (Changelog)

### `v0.9.0` — CONV MIRV Auto-Targeting Mode (`AUTO` Button)
- **Thêm nút bật/tắt `AUTO` ngay dưới khung `WARHEADS: X` (`(24, 74)`, `148×34 px`):** Có hiệu ứng sáng viền khi rê chuột vào; bấm chuột trái để chuyển đổi `AUTO` ↔ `AUTO: ON` (viền xanh lục), chặn click không phóng nhầm đầu đạn.
- **Tự động dò tâm khung vàng & phóng theo nhịp xác nhận tiêu diệt:** Khi bật `AUTO`, tia laser chuyển viền xanh lục, trượt mượt (`3200 u/s`) tới đúng tâm `(X, Y)` từng tàu địch còn sống (`CollectAliveStrikeTargets` dùng `GetNodeScreenPos` + `ScreenToWorld`, bám theo tàu di chuyển), giữ khóa `90ms`, phóng 1 đầu đạn rồi chờ `480ms` để đạn nổ và cập nhật `IsShipAlive` trước khi sang tàu tiếp theo.
- **Tự xả nốt đạn dư khi địch đã chết hết:** Nếu hết tàu địch còn sống mà vẫn còn warheads dự trữ, tia laser tự chọn tọa độ `X` ngẫu nhiên trong `[-1400, +1400]` bắn nốt cho đến `0` rồi tự thoát scene.
- Đã kiểm thử thực tế 18/18 đầu đạn qua 3 đợt liên tiếp không lỗi và sao lưu vào `backups/v0.9.0_working/`.

### `v0.8.2` — Nuclear MIRV 6-Warhead Salvo with Left/Right Flankers (`3600 u/s`)
- **Nâng số đầu đạn Nuclear MIRV (`MDL_R3_MIRV_SILO`) từ `4` → `6` quả (`warhead_dive_speed: 3600.0`):**
  - 4 quả đầu (`#1`–`#4`) spawn thẳng phía trên từng tàu mục tiêu được phân công.
  - 2 quả cuối (`#5`, `#6`) luôn spawn cố định ở mép trên bên trái (`x = -1250`) và mép trên bên phải (`x = +1250`) của strike scene, bổ nhào thẳng đứng xuống (có tự giãn tầng nếu trùng cột với tàu ở rìa).
- Đã kiểm thử thực tế thành công và sao lưu vào `backups/v0.8.2_working/`.

### `v0.8.1` — Strike Scene Yellow Square Target Highlighting
- **Highlight toàn bộ tàu mục tiêu trong strike scene (`DrawStrikeTargetBoxes` trong `HookHudRender` `0x29A7D0`):** Chiếu tọa độ từng tàu địch còn sống (`DefendingShipsVec` / `ActiveStrikeShipsVec`, kiểm tra `IsShipAlive`) bằng `GetNodeScreenPos` (`RVA 0x48B10`) để vẽ khung vuông màu vàng sáng `52×52 px` (`#FFF070`, nét `2.0px`) chuẩn màn hình, giúp người chơi dễ nhìn vị trí mục tiêu khi ngắm laser `manual_aim` và theo dõi tàu nổ trong cả 2 biến thể MIRV.
- Đã kiểm thử thực tế thành công và sao lưu vào `backups/v0.8.1_working/`.

### `v0.8.0` — Conventional MIRV (`manual_aim` Laser), Native `Warheads: X` HUD & Box2D Hypersonic Cap-Breaker
- **Thêm biến thể Conventional MIRV độc lập (`MDL_R3_MIRV_CONV_SILO` → 6× `MDL_MIRV_X32_CONV`):** Hỗ trợ mảng `variants` trong `mirv.json` cho phép cấu hình riêng biệt từng loại MIRV (số đầu đạn, tốc độ, bán kính EMP, chế độ bay). Đầu đạn `MDL_MIRV_X32_CONV` tách riêng hoàn toàn khỏi `MDL_NUKE_X32_CONV` vanilla.
- **Chế độ ngắm thủ công bằng tia laser thẳng đứng (`entry_mode: "manual_aim"`):** Hook `HUD::Render` (`RVA 0x29A7D0`) vẽ tia laser mảnh (lõi trắng `0.6px` + glow `1.8px`) kèm tâm ngắm bám theo con trỏ ảo của game (`DAT_1403C0D40`), giữ các đầu đạn dự trữ ngoài màn hình và phóng thẳng đứng xuống tại cột `X` người chơi bấm chuột trái (có kích nổ trực tiếp `explosive = 1900`, `ap = 180`, `blastType = 1`).
- **HUD góc trên trái `Warheads: X`:** Vẽ khung bán trong suốt viền hổ phách + chữ `Warheads: X` bằng font native của HighFleet (`vcr_21` / `dinpro_*`) ngay trong HUD render pass (`0x29A7D0`).
- **Phá trần tốc độ Box2D (`100 m/s` = `2000 u/s`) cho cả Nuclear MIRV (`5000 u/s`) & CONV MIRV (`20000 u/s`):** Cập nhật vị trí rơi siêu thanh ở độ cao `y < -150` và bật Box2D Bullet CCD (`b2Body + 0x04 |= 0x0008`) khi tiến vào vùng tàu để vừa lao siêu nhanh vừa không bị xuyên tàu.
- Đã kiểm thử thực tế đạt **12/12 hook `MH_OK`** và sao lưu vào `backups/v0.8.0_working/`.

### `v0.7.0` — Fix Enemy Nuclear Blast Damage Cap & Strategic Fleet BDA Logging
- **Sửa lỗi bóp nhầm sát thương hạt nhân lên tàu địch (`HookCalcEmpStrength`, `RVA 0x2123E0`):** Trước đây bộ lọc `maxCap > 100.0f` bắt nhầm cả lời gọi sát thương vật lý lên tàu AI (`0xE6B75`, vốn cũng truyền `maxCap = 999.0f`), khiến tàu địch chỉ nhận `~0.26` sát thương. Đã chuyển sang lọc chính xác theo `_ReturnAddress()` == `0x1162D1` (nhánh EMP duy nhất trong `Explosion::Update`), giữ nguyên sát thương vật lý hạt nhân toàn phần ở cả tâm nổ lẫn bán kính rộng.
- **Thêm log đánh giá thiệt hại chiến lược (`HookApplyNukeFleet`, `RVA 0xF0CC0`):** Ghi `[MIRV-BDA]` trực tiếp trên bản đồ chiến lược ngay khi sóng nổ quét qua từng hạm đội, kèm thêm `blastType` (`+0x2E4`) và `exp` (`+0x2DC`) vào `[MIRV-DETONATE]`.
- Đã kiểm thử thực tế đạt **11/11 hook `MH_OK`**, xác nhận tiêu diệt **15/15 tàu địch (0 tàu sống sót)** qua 4 hạm đội (`OSPREY`, `URAGAN`, `BURAN`, `KESTREL`) và sao lưu vào `backups/v0.7.0_working/`.

### `v0.6.0` — Strategic 1000km MIRV EMP Wave, Persistent Red Ring & Extended Strike Scene
- **Sóng xung kích & EMP chiến lược độc quyền MIRV (`CreateStrategicExplosion`, `RVA 0xF11B0`):** Thêm `"strategic_blast_radius_km": 1000.0`, chỉ áp dụng cho `carrier_oid` (bỏ qua hoàn toàn tên lửa thường như `MDL_NUKE_01`).
- **Hiển thị vòng đỏ rõ tới mép sóng (`ExplosionRender`, `RVA 0x104BF0`):** Chống mờ sớm do suy giảm $1/R^3$, giữ vòng đỏ sáng rõ từ `0 km` → `1000 km`.
- **Cân bằng thời lượng EMP (`CalcEmpStrength`, `RVA 0x2123E0`):** Thêm `"emp_max_hours": 4.0` (giảm mượt `4.0h` → `0.8h` trên toàn bán kính cho cả hạm đội địch lẫn người chơi, không bị tràn số).
- **Kéo dài `strikeScene` (`UpdateMissileStrikeScene`, `RVA 0x2D4330`):** Thêm `"strike_scene_extra_sec": 2.0`, giữ màn không kích mở đến khi toàn bộ đầu đạn MIRV nổ xong rồi nán thêm `2.0` giây.
- Đã kiểm thử thực tế đạt **10/10 hook `MH_OK`** và sao lưu vào `backups/v0.6.0_working/`.

### `v0.5.0` — Target-Aligned Simultaneous Dive, Airburst Guard & True HP Fix
- **Spawn thẳng trên từng tàu mục tiêu (`spawn_above_target: true`):** Thêm `ReadCreatureCenterXY` đọc tọa độ thực từ `Creature + 0x1330` (vector linh kiện của tàu), căn độ cao theo cả `shipY` để các tàu đứng tách biệt (`|Δx| >= 220`) bị đánh đồng loạt cùng lúc, còn các đầu đạn trùng tàu được giãn tầng `>= 1200` đơn vị.
- **Sửa tận gốc lỗi nổ sớm giữa trời (`HookBodyOnDestroy`, `RVA 0x23AC0`):** Chặn nhánh airburst chỉ xét trục `X` tại `callerRVA = 0x3816A` khi khoảng cách 2D thực tế tới tàu mục tiêu vẫn `> 300` đơn vị, đồng thời ghi log chi tiết `[MIRV-GUARD]` và `[MIRV-DETONATE]`.
- **Sửa lỗi game reset máu về `10.0` (`HookBodySetHealth`, `RVA 0x51DE0`):** Chặn lệnh `SetHealth(10.0f)` ở tick 0 của `case 10:` (`callerRVA = 0x3840D`), giữ nguyên `warhead_health` (`80.0`).
- Đã kiểm thử đạt **16/16 đầu đạn** qua 4 trận liên tiếp và sao lưu vào `backups/v0.5.0_working/`.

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
| `UpdateMissileStrikeScene` | `0x2D4330` | `bool __fastcall(void)` | Giữ scene mở đến khi toàn bộ đầu đạn MIRV nổ xong + nán thêm `strike_scene_extra_sec` giây |
| `InitCraftsVsMissileScene` | `0x2D0D20` | `void __fastcall(void)` | Nhân `m_count` của tên lửa chiến lược khi vào scene máy bay đánh chặn (`CraftsVsMissile.seria`) |
| `DefinePartEx` | `0x21B190` | `void* __fastcall(void*, const char*, void*, int)` | Hoán đổi `carrier_oid` → `submunition_oid` trong lúc sinh đầu đạn MIRV |
| `AssignMissileTargetAndLogic` | `0x263700` | `void __fastcall(void*, void*)` | Gán mục tiêu riêng biệt (`Body + 0x490`), đặt tọa độ bổ nhào trên từng tàu và buff tốc độ/máu |
| `Body::OnDestroy` | `0x23AC0` | `void __fastcall(void*)` | Chặn kích nổ sớm chỉ xét trục `X` (`0x3816A`) khi `dist2D > 300` và ghi log chẩn đoán `[MIRV-DETONATE]` |
| `Body::SetHealth` | `0x51DE0` | `void __fastcall(void*, float)` | Chặn lệnh reset máu về `10.0` ở tick 0 (`0x3840D`) để giữ nguyên `warhead_health` cho đầu đạn MIRV |
| `CreateStrategicExplosion` | `0xF11B0` | `void __fastcall(void*, float, uint32_t)` | Ghi đè `Missile::m_explosive` (`+0x2F0`) để chỉnh bán kính sóng chiến lược độc quyền cho MIRV |
| `ApplyNukeFleet` | `0xF0CC0` | `void __fastcall(void*, float, float, float, uint8_t)` | Ghi log BDA chiến lược `[MIRV-BDA]` (số tàu trước/sau khi sóng nổ hạt nhân đánh trúng hạm đội) |
| `Explosion::Render` | `0x104BF0` | `void __fastcall(void*)` | Giữ vòng tròn đỏ sóng EMP/xung kích sáng rõ suốt dải `0 km` → `R_max` |
| `CalcEmpStrength` | `0x2123E0` | `float __fastcall(float, float, float)` | Cân bằng thời lượng EMP (`emp_max_hours`) chỉ tại caller `0x1162D1`, không bóp sát thương vật lý tại `0xE6B75` |
| `HUD::Render` | `0x29A7D0` | `void __fastcall(void*)` | Vẽ tia laser ngắm dọc `manual_aim` và bảng HUD góc trên trái `Warheads: X` ngay trong HUD render pass đang mở |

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
| `ActiveStrikeMissilesVec` | RVA `0x7FC73D8` | `std::vector<Link>` | Danh sách đầu đạn `Body*` đang còn bay trong màn không kích |
| `DefendingShipsVec` | RVA `0x3FAA5D8` | `std::vector<Link>` | Danh sách tàu địch phòng thủ trong tactical strike scene (`stride = 0x18`, `Creature*` tại `+0x08`) |
| `Body::x` / `Body::y` | `+0x128` / `+0x12C` | `float` | Tọa độ hiện tại của `Body` trong tactical scene |
| `Body::angle` | `+0x138` | `float` | Góc mũi hiện tại của `Body` (radian) |
| `Body::m_health` / `m_health_max` | `+0x2C8` / `+0x2CC` | `float` | Máu hiện tại và máu tối đa của đầu đạn |
| `Body::projectile_logic` | `+0x3C4` | `int32_t` | Mã logic đạn đạo (`10` = tên lửa chiến lược dẫn đường) |
| `Body::projectile_link_1` | `+0x490` | `Link` | Liên kết tới tàu mục tiêu mà tên lửa đang homing |
| `Creature::parts` | `+0x1330` | `std::vector<Link>` | Danh sách `Body*` linh kiện của tàu địch dùng để tính tâm `(shipX, shipY)` thực tế |
| `Link::target` | `+0x08` | `Missile*` | Con trỏ tới đối tượng tên lửa chiến lược |
| `Missile::m_count` | `+0x248` | `int32_t` | Số lượng tên lửa sẽ spawn vào tactical scene (game tự đặt về `0` sau khi spawn xong) |
| `Missile::m_oid` | `+0x2B8` | `EscadraString` | Chuỗi định danh tên lửa theo layout MSVC `std::string` (`len` ở `+0x10`, `cap` ở `+0x18`, heap nếu `cap > 15`) |
| `Missile::m_explosive` | `+0x2F0` | `float` | Cường độ nổ chiến lược dùng để tạo vòng sóng xung kích & EMP |
| `Explosion::intensity` / `radius` / `explosive` / `is_nuclear` | `+0x24C` / `+0x254` / `+0x258` / `+0x260` | `float` / `uint8_t` | Trạng thái vòng sóng hạt nhân chiến lược (`1` đơn vị bán kính = `0.7 km`) |
| `Body::explosive` / `ap` / `blast_type` | `+0x2DC` / `+0x2E0` / `+0x2E4` | `float` / `float` / `int32_t` | Cường độ nổ, xuyên giáp và loại vụ nổ của đầu đạn (`1` = conventional, `4` = nuclear) |
| `Body::b2Body` | `+0x178` | `b2Body*` | Con trỏ thân vật lý Box2D (`m_flags` `uint16_t` tại `+0x04`, `e_bulletFlag = 0x0008` bật CCD) |
| `ScreenToWorld` / `GetNodeScreenPos` | RVA `0x1A8670` / `0x48B10` | hàm nội bộ | Chuyển tọa độ con trỏ ảo `DAT_1403C0D40` (`RVA 0x3C0D40`) sang tọa độ thế giới trong strike scene |
| `DrawThickLine` / `GetGameFont` / `DrawFontText` | RVA `0x248BA0` / `0x1A8710` / `0x16F290` | hàm nội bộ | Vẽ đường laser world-space, khung HUD screen-space và chữ bằng font native của game |
| `Fleet::ship_count` | `+0x108` | `size_t` | Số lượng tàu hiện có trong hạm đội trên bản đồ chiến lược (dùng để tính BDA trước/sau nổ) |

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
3. Ví dụ cấu hình `mirv.json` (hỗ trợ đa biến thể `variants`):
   ```json
   {
       "enabled": true,
       "carrier_oid": "MDL_R3_MIRV_SILO",
       "submunition_oid": "MDL_NUKE_04",
       "warhead_count": 4,
       "independent_targeting": true,
       "top_down_attack": true,
       "spawn_above_target": true,
       "top_down_altitude": 1400.0,
       "salvo_spacing_x": 450.0,
       "warhead_health": 80.0,
       "warhead_dive_speed": 3600.0,
       "strategic_blast_radius_km": 1000.0,
       "emp_max_hours": 4.0,
       "strike_scene_extra_sec": 2.0,
       "variants": [
           {
               "carrier_oid": "MDL_R3_MIRV_SILO",
               "submunition_oid": "MDL_NUKE_04",
               "warhead_count": 6,
               "strategic_blast_radius_km": 1000.0,
               "warhead_dive_speed": 3600.0,
               "vertical_stagger": 1200.0,
               "spawn_above_target": true,
               "force_ballistic_logic": false,
               "entry_mode": "above_target",
               "interval_sec": 0.0
           },
           {
               "carrier_oid": "MDL_R3_MIRV_CONV_SILO",
               "submunition_oid": "MDL_MIRV_X32_CONV",
               "warhead_count": 6,
               "strategic_blast_radius_km": 0.0,
               "warhead_dive_speed": 20000.0,
               "vertical_stagger": 200.0,
               "spawn_above_target": false,
               "force_ballistic_logic": false,
               "entry_mode": "manual_aim",
               "interval_sec": 0.0
           }
       ]
   }
   ```
   - `submunition_oid`: Để chuỗi rỗng `""` nếu muốn sinh `warhead_count` bản sao của chính `carrier_oid`.
   - `carrier_oids`: Có thể dùng mảng `["MDL_R3_MIRV_SILO", "..."]` nếu muốn áp dụng cho nhiều loại tên lửa mang.
   - `independent_targeting`: `true` để chia đều các đầu đạn khóa từng tàu địch khác nhau.
   - `top_down_attack`: `true` để bổ nhào từ đỉnh màn hình; `false` để bay ngang từ 2 bên hông.
   - `spawn_above_target`: `true` để spawn thẳng trên đầu từng tàu mục tiêu (đồng loạt nếu các tàu tách biệt, tự giãn tầng nếu trùng tàu); `false` để rải đều theo phương ngang.
   - `top_down_altitude`: Độ cao xuất phát phía trên đỉnh màn hình (`1050`–`4000`, mặc định `1400.0`).
   - `salvo_spacing_x`: Khoảng giãn cách giữa các đầu đạn (`0`–`2000`, mặc định `450.0`).
   - `warhead_health`: Máu đầu đạn MIRV (`0` = giữ nguyên mặc định game, tối đa `10000`, mặc định `80.0`).
   - `warhead_dive_speed`: Vận tốc lao xuống ban đầu (`0` = giữ nguyên mặc định game, tối đa `15000`, mặc định `3600.0`).
   - `strategic_blast_radius_km`: Bán kính sóng xung kích & EMP trên bản đồ chiến lược độc quyền cho MIRV (`0` = mặc định game, tối đa `2000`, mặc định `1000.0` km).
   - `emp_max_hours`: Thời lượng EMP tối đa ở sát tâm nổ (`0`–`72` giờ trong game, mặc định `4.0` giờ, giảm mượt về `20%` ở mép bán kính).
   - `strike_scene_extra_sec`: Số giây giữ mở thêm màn không kích sau khi toàn bộ đầu đạn MIRV nổ xong (`0`–`10` giây, mặc định `2.0` giây).

---

## Phiên bản Sao lưu (Fallback Backups)

| Phiên bản | Thư mục | Mô tả |
|---|---|---|
| `v0.9.0` | `backups/v0.9.0_working/` | Thêm chế độ **Auto-Targeting** cho CONV MIRV: nút `AUTO` góc trên trái, tia laser xanh trượt mượt khóa tâm từng khung vàng (`480ms` xác nhận diệt tàu), tự bắn random nốt đạn dư |
| `v0.8.2` | `backups/v0.8.2_working/` | Nâng Nuclear MIRV lên 6 đầu đạn (`3600 u/s`): 4 quả trên mục tiêu + 2 quả bọc sườn mép trên trái/phải (`x = ±1250`) |
| `v0.8.1` | `backups/v0.8.1_working/` | Bản `v0.8.0` + khung vuông màu vàng `52×52 px` highlight toàn bộ tàu mục tiêu còn sống trong strike scene (dùng `GetNodeScreenPos` `0x48B10`) |
| `v0.8.0` | `backups/v0.8.0_working/` | Bản hoàn chỉnh 12/12 hook: thêm biến thể CONV MIRV (`manual_aim` laser dọc + HUD `Warheads: X` trong `HUD::Render` `0x29A7D0`), phá trần tốc độ Box2D (`5000 u/s` Nuke / `20000 u/s` CONV) + Bullet CCD |
| `v0.7.0` | `backups/v0.7.0_working/` | Bản hoàn chỉnh 11/11 hook: sửa lỗi bóp sát thương nuke lên tàu AI (`0x1162D1`) + log BDA chiến lược `[MIRV-BDA]` (`0xF0CC0`), kiểm chứng diệt 100% tàu địch |
| `v0.6.0` | `backups/v0.6.0_working/` | Bản hoàn chỉnh 10/10 hook: MIRV Top-Down đồng loạt + Airburst Guard + True HP 80 + EMP 1000km (4h, vòng đỏ toàn dải) + Extended Strike Scene (+2s) |
| `v0.5.0` | `backups/v0.5.0_working/` | Spawn thẳng trên từng tàu + Đổ bộ đồng loạt thông minh + Chặn nổ sớm `0x3816A` + Giữ nguyên máu `80/80` (`0x51DE0`) |
| `v0.4.0` | `backups/v0.4.0_working/` | MIRV 1→N + Independent Targeting + Top-Down Reentry + Staggered Formation + Health/Speed Buffs |
| `v0.2.0` | `backups/v0.2.0_working/` | MIRV 1→N cơ bản (chưa có independent targeting & top-down) |

---

## Hạng mục cần test sâu thêm (Pending Deep Testing)

- [ ] Test trường hợp máy bay địch đánh chặn tên lửa MIRV (`InitCraftsVsMissileScene`).
- [ ] Test phóng nhiều quả MIRV nối tiếp nhau vào cùng một hạm đội địch.
- [ ] Test khi `warhead_count` lớn hơn (`6`–`8` đầu đạn) về hiệu năng và phân bố độ cao spawn.
- [ ] Test tương thích song song khi bật đầy đủ `ammo_extended.dll` và `ShipworksExtended.dll` trong chiến dịch dài.
- [ ] Test trường hợp tên lửa địch (AI) phóng cùng `carrier_oid` (nếu AI có sử dụng).
