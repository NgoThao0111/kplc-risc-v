## 1. Truy cập biến toàn cục qua một thanh ghi nền (lợi nhiều nhất)
Hiện tại mỗi lần đọc/ghi biến toàn cục tốn `la` + `lw/sw`. Có **94 lệnh `la`**, và trong RARS mỗi `la` thực chất là 2 lệnh máy (`auipc` + `addi`).
```asm
la t1, N          →   sw t0, 4(gp)      # gp = địa chỉ đầu .data
sw t0, 0(t1)
```
Cách làm: ở `main` thêm một lần `la gp, I` (biến đầu tiên của `.data`), rồi lưu offset của từng biến (bạn đã có `globalSizes`). Từ đó `genVariableValue/Store/Address` chỉ cần sinh `lw/sw/addi rd, off(gp)`. Thủ tục không được sửa `gp`, và điều này đúng sẵn vì compiler không bao giờ ghi vào `gp`.

## 2. Toán hạng hằng tức thời và thanh ghi `zero` (nạp hằng trễ)
Có 19 chỗ `li` rồi dùng ngay trong `add/sub/branch`, trong đó có 13 lệnh `li tX, 0`:
```asm
li t1, 1 ; sub a0, t0, t1   →  addi a0, t0, -1
li t1, 0 ; beq t0, t1, L1   →  beq t0, zero, L1
li t1, 1 ; add t0, t0, t1   →  addi t0, t0, 1
```
Cách làm: trong `genAdd/genSub/genBxx`, nếu lệnh cuối là `li b, c` với `b` là thanh ghi đỉnh thì xoá lệnh đó. Sau đó sinh `addi` (khi `c` nằm trong [-2048, 2047]), hoặc dùng `R_ZERO` khi `c == 0`. Cách này giống kiểu peephole `valueReg/genMoveTop` bạn đang dùng. Có thể tận dụng thêm cho `mul`: nhân với `2^k` thì đổi thành `slli`, nhân với 1 hoặc cộng 0 thì bỏ hẳn.

## 3. Gộp hằng (constant folding)
Nếu cả hai toán hạng đều là `li` thì tính luôn lúc biên dịch: `li t0,2; li t1,3; mul t0,t0,t1` thành `li t0, 6`. Chỉ cần thêm một nhánh nhỏ trong cùng các hàm `gen*` ở mục 2.

## 4. Theo dõi giá trị thanh ghi trong khối cơ bản (value tracking)
Ghi nhớ thanh ghi nào đang giữ giá trị gì, và xoá hết thông tin này khi gặp nhãn, `jal`, hoặc `sw` qua con trỏ (tham biến, mảng):
- **`a7` của syscall:** có 39 lệnh `li a7`. Trong `HANOI` có 4 lệnh `WRITEI` liên tiếp đều sinh `li a7, 1`, nên bỏ được 3 lệnh. `ecall` in/đọc của RARS không làm thay đổi `a7`.
- **Load ngay sau store:**
  ```asm
  la t0, C ; sw a0, 0(t0)
  la t0, C ; lw a0, 0(t0)    ← a0 đã chứa C, bỏ được cả 2 lệnh
  ```
- `mv fp, sp` ở đầu `main` là thừa vì biến của main nằm trong `.data` và không có gì dùng `fp` ở đó.