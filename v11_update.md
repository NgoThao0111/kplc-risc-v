# v1.1: 4 kỹ thuật tối ưu cục bộ

v1.1 thêm 4 kỹ thuật vào mã sinh ra của v1. Tất cả nằm trong `codegen.c` và được làm **ngay lúc sinh mã**, không cần duyệt lại mã.

| Kỹ thuật | Trước | Sau |
|---|---|---|
| Tính hằng lúc dịch | `32 + 32` → `li`, `li`, `add` | `li t0, 64` |
| Giản lược đại số | `Y * 1` → `li`, `mul` | không sinh lệnh nào |
| Giảm chi phí tính toán | `Y * 16` → `li`, `mul` | `slli t0, t0, 4` |
| Truyền hằng cục bộ | đọc `X` sau `X := 3` → `la`, `lw` | `li t0, 3` |

## Nền tảng chung: `takeConstant`

Biểu thức được tính trên ngăn xếp thanh ghi `t0..t6`. Một toán hạng là hằng khi lệnh vừa sinh là `li r, c`, với `r` là thanh ghi của toán hạng đó. `takeConstant(r, &c)` kiểm tra điều này; nếu đúng thì xoá lệnh `li` và trả hằng về cho trình biên dịch dùng.

Nếu cuối cùng không tối ưu được, hàm gọi sinh lại đúng lệnh `li` đã xoá.

## 1. Tính hằng lúc dịch

Khi cả hai toán hạng đều là hằng, trình biên dịch tính luôn kết quả.

```asm
li t0, 32
li t1, 32          →    li t0, 64
add t0, t0, t1
```

- Áp dụng cho `+ - * /` và đổi dấu (`genAdd`, `genSub`, `genMul`, `genDiv`, `genNeg`), và cho chỉ số mảng là hằng (`genScale`).
- Biểu thức lồng nhau tự rút gọn dần: `(7 - 2) * 6 / 4` thành `5 * 6 / 4`, `30 / 4`, rồi `7`.
- `wrapAdd`, `wrapSub`, `wrapMul` tính trên số không dấu 32 bit, nên khi tràn số kết quả vẫn giống lệnh máy.
- Không tính trước phép chia cho 0, để lúc chạy quyết định.

## 2. Giản lược đại số

Khi toán hạng phải là hằng đặc biệt, phép tính không cần thực hiện.

| Biểu thức | Kết quả |
|---|---|
| `x + 0`, `x - 0`, `x * 1`, `x / 1` | giữ nguyên `x`, không sinh lệnh |
| `x * 0` | `li t0, 0` |

Giới hạn: chỉ xét hằng ở **bên phải**. `0 + x` và `1 * x` chưa được giản lược. Với `x * 0`, lệnh đọc `x` vẫn còn; xoá nó là việc của kỹ thuật bỏ mã chết (v1.2).

## 3. Giảm chi phí tính toán

Phép nhân đắt hơn phép dịch bit, nên `x * 2^k` được thay bằng dịch trái `k` bit. `log2Exact` tìm `k`.

```asm
li t1, 16
mul t0, t0, t1     →    slli t0, t0, 4
```

Giới hạn:
- `x * 3` vẫn dùng `mul`, vì 3 không phải luỹ thừa của 2.
- `x / 2^k` vẫn dùng `div`. Dịch phải làm tròn xuống, còn `div` làm tròn về 0, nên hai cách cho kết quả khác nhau với số âm: `-7 / 2 = -3`, nhưng dịch phải `-7` một bit được `-4`.

## 4. Truyền hằng cục bộ

Sau `X := 3`, trình biên dịch nhớ rằng `X` đang chứa 3. Lần đọc `X` tiếp theo sinh `li` thay cho đọc bộ nhớ.

```asm
; X := 3; Z := X + 4        (phần tính X + 4)
la t0, X
lw t0, 0(t0)
li t1, 4           →    li t0, 7
add t0, t0, t1
```

Vì `X` trở thành `li t0, 3`, kỹ thuật 1 tính tiếp được `3 + 4 = 7`. `Z` cũng được nhớ là 7, và cứ thế tiếp tục.

| Hàm | Việc làm |
|---|---|
| `rememberStore` | Khi gán: nhớ hằng mới, hoặc quên hằng cũ nếu giá trị gán không phải hằng |
| `genKnownConstant` | Khi đọc: nếu biết hằng thì sinh `li` |
| `forgetConstants` | Quên tất cả |

Kỹ thuật chỉ có tác dụng **trong một khối cơ bản**. `forgetConstants` được gọi khi:
- gặp nhãn, vì có thể nhảy tới từ nơi khác với giá trị khác;
- gặp lệnh nhảy hoặc rẽ nhánh, vì khối cơ bản kết thúc;
- gọi thủ tục, hàm, vì nơi được gọi có thể đổi biến;
- ghi qua tham biến hoặc phần tử mảng, vì có thể trúng biến bất kỳ.

Chỉ theo dõi biến đơn, tham trị và giá trị trả về của hàm. Lệnh `sw` của phép gán vẫn giữ nguyên.

## Chương trình test: `tests/v11.kpl`

Mỗi phần của chương trình ứng với một kỹ thuật, chú thích bên phải là kết quả mong đợi. Phần 4 có hai trường hợp phải **quên** hằng: `X` đổi trong nhánh `IF`, và `X` đổi qua tham biến `P` trong `SETVAR`.

```bash
make
./kplc tests/v11.kpl run/v11.asm
java -jar rars1_6.jar nc run/v11.asm      # rars1_6.jar có ở nhánh AI-v2 và main
```

Kết quả, giống hệt v1:

```
64 7 -15 6 6 6 6 6 0 12 96 18 7 24 10 50 50      (mỗi số một dòng)
```

Số lệnh trong file `.asm` sau khi thêm lần lượt từng kỹ thuật:

| Bản | Tổng số lệnh | `mul` | `div` | `lw` |
|---|---|---|---|---|
| v1 | 221 | 8 | 2 | 26 |
| + Tính hằng | 206 | 6 | 1 | 26 |
| + Giản lược đại số | 197 | 4 | 0 | 26 |
| + Giảm chi phí | 195 | 2 | 0 | 26 |
| + Truyền hằng (v1.1) | 186 | 1 | 0 | 22 |

Số lệnh đếm theo dòng trong `.asm`, chưa tính việc RARS tách giả lệnh như `la` thành 2 lệnh máy.
