## Thay đổi cần làm
Đặt biến vào thanh ghi (lợi nhiều nhất)**

| Loại biến | Nơi đặt |
|---|---|
| Biến cục bộ, tham số của thủ tục lá | `t`, hoặc giữ nguyên trong `a0..a7` |
| Biến cục bộ còn sống qua lời gọi | `s`, cất và khôi phục ở đầu/cuối thủ tục |
| Biến toàn cục đơn, không bị truyền `var` | một thanh ghi `s` cố định cho cả chương trình |
| Mảng, biến bị truyền `var`, biến cục bộ bị thủ tục con dùng | bộ nhớ, như hiện nay |

- Cách làm cho biến toàn cục đúng được vì KPL dịch cả chương trình một lần.
- Mỗi thanh ghi `s` phải cất tốn thêm 2 lệnh `sw/lw`, nên chỉ dùng khi biến xuất hiện hơn 2 lần.
- `instructions.h` chưa có thanh ghi `s`, cần thêm `s1..s11`.

## Cách làm

**Lượt 1: chỉ thu thập thông tin, bỏ mã sinh ra.** Các hàm `gen*` hiện có đã đủ chỗ để ghi nhận:

| Thông tin | Ghi nhận ở đâu |
|---|---|
| Biến đơn hoặc tham số bị lấy địa chỉ (truyền `var`) | `genLValueAddress` |
| Biến cục bộ bị thủ tục con dùng | khi `computeNestedLevel(...) > 0` |
| Số lần dùng biến | `genVariableValue/Store`, `genParameterValue/Store` |
| Thủ tục có gọi thủ tục khác không | `genCallBegin` |

**Giữa hai lượt: chọn thanh ghi** theo bảng ở câu trả lời trước. Hai lượt khai báo biến theo cùng thứ tự, nên lưu kết quả theo số thứ tự khai báo.

**Lượt 2: sinh mã thật.** Biến có thanh ghi thì dùng thẳng thanh ghi đó.

## Điểm bắt buộc phải đổi trong `codegen.c`

Nếu chỉ thay `lw t0,-16(fp)` bằng `mv t0,s2` thì **số lệnh không giảm**. Vì vậy ngăn xếp `t0..t6` phải lưu *toán hạng* thay vì mặc định giá trị nằm ở `t(top-1)`:

```c
typedef struct { Register reg; } Operand;   // t_i, hoặc thanh ghi của biến
Operand stack[...];
```

- Đọc biến: chỉ đẩy `s2` lên ngăn xếp, **không sinh lệnh**.
- Phép cộng: `add t0, s2, t1`, kết quả luôn ghi vào `t`, không ghi đè lên biến.
- Gán: sửa đích của lệnh cuối, `add t0,s2,t1` thành `add s2,s2,t1`. `genMoveTop` đã làm kiểu này.

Với `X + F(...)`, nếu `F` có thể sửa `X` thì phải chép `X` sang `t` trước khi gọi. Nếu không, kết quả sẽ khác bản hiện tại.

## Các file phải sửa

- `instructions.h/.c`: thêm `s1..s11`.
- `codegen.c`: thu thập thông tin, cấp phát, ngăn xếp toán hạng, prologue/epilogue. Đây là phần chính.
- `main.c`: gọi `compile()` hai lần, đặt lại các bộ đếm ở giữa.
- `optimizer.c`: hiểu các thanh ghi `s`.
- `parser.c`: gần như không đổi.