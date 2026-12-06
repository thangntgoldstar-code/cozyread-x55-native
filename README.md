# CozyRead Native C++ (Powkiddy X55 · ROCKNIX ARM64)

Thư mục này chứa toàn bộ mã nguồn C++ native (SDL2 + OpenGL ES 2.0 + NanoVG + MuPDF + miniz) và workflow GitHub Actions để biên dịch cho Powkiddy X55 chạy ROCKNIX.

## Cấu trúc thư mục
- `.github/workflows/build-x55-rocknix.yml`: Tự động tải thư viện phụ thuộc, font tiếng Việt, biên dịch MuPDF tĩnh và xuất file `CozyRead-X55-ROCKNIX.zip`.
- `src/`: Mã nguồn C++ thuần dựng lại 100% giao diện, 8 kiểu thư viện 2D/3D, hiệu ứng lật trang Cong 3D, xoay 4 hướng, zoom 300%, âm thanh SFX, đọc EPUB/PDF/CBZ/TXT.
- `rocknix/CozyRead.sh`: Script khởi chạy trên ROCKNIX (`/storage/roms/ports/`).

## Cách build trên GitHub
1. Tạo repository mới trên GitHub và upload **toàn bộ nội dung bên trong thư mục `cozyread-x55-cpp/`** lên nhánh `main`.
2. Vào tab **Actions** -> chạy workflow **Build CozyRead Native C++ for Powkiddy X55 (ROCKNIX)**.
3. Tải artifact **CozyRead-X55-ROCKNIX.zip**, giải nén chép `CozyRead.sh` và thư mục `cozyread/` vào `roms/ports/` trên thẻ nhớ X55.
