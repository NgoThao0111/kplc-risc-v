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

## 5. Vòng FOR kiểm tra ở cuối khi cận là hằng và `lo ≤ hi`
```asm
# hiện tại (mỗi vòng)            # đề xuất
L: lw t0,I ; li t1,4 ; bgt ..     L: <body>
   <body>                            lw t0,I ; addi t0,t0,1 ; sw t0,I
   lw t0,I ; addi ; sw               li t1,4 ; ble t0,t1,L
   j L
```
Cách này bỏ được 1 lệnh `lw` và lệnh `j` trong mỗi vòng FOR. Giá trị `i` vừa tăng đã nằm sẵn trong thanh ghi nên so sánh luôn được. Với `WHILE`, đảo vòng lặp sẽ phải nhân đôi phần điều kiện, làm **tăng** số lệnh tĩnh, nên chỉ nên làm nếu bạn đo số lệnh thực thi.

## 6. Gộp phép cộng offset vào lệnh `lw/sw`
Với `A[3]` hoặc `addi r, fp, off` rồi `lw r, 0(r)`, có thể đổi thành `lw r, off(fp)`. Peephole này áp dụng khi lệnh cuối là `addi rd, base, k` và lệnh tiếp theo là `lw/sw x, 0(rd)`.

## 7. Prologue/epilogue gọn hơn (cần thêm phân tích)
- **Thủ tục lá** (không có lệnh `jal`): không cần lưu và khôi phục `ra`.
- **Tham trị chỉ được đọc**, không bị ghi, không bị thủ tục con truy cập và thủ tục không gọi hàm khác: có thể để nguyên trong `a0..a7` thay vì `sw` vào khung rồi `lw` ra lại. Ví dụ trong `HANOI`, `N/S/Z` mỗi biến bị `lw` 3–4 lần.

## 8. Peephole cho luồng điều khiển
Đây là các phép dọn dẹp chạy một lần trên `CodeBlock` sau khi sinh mã:
- `j L` ngay trước `L:` thì bỏ `j`.
- Lệnh nằm sau `j`/`ret` mà không có nhãn đứng trước là mã chết, bỏ được.
- Mẫu `bxx L1; j L2; L1:` đổi thành `b!xx L2`.
- `j L1` trong đó `L1:` chỉ chứa `j L2` thì nhảy thẳng tới `L2`.