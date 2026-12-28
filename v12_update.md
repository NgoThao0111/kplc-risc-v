# v1.2: thêm 3 kỹ thuật tối ưu

v1.2 giữ nguyên 4 kỹ thuật của v1.1 (xem `v11_update.md`) và thêm 3 kỹ thuật mới.

| Kỹ thuật | Bỏ đi |
|---|---|
| Bỏ mã không đến được | lệnh mà không đường chạy nào đi tới |
| Tối ưu dòng điều khiển | lệnh nhảy trung gian, lệnh nhảy thừa, nhãn thừa |
| Bỏ mã chết | lệnh có chạy nhưng kết quả không ai dùng |

Khác với v1.1, các kỹ thuật này cần nhìn thấy cả đoạn mã phía sau. Vì vậy chúng nằm trong file mới `optimizer.c` và chạy **sau khi sinh mã xong**. `main.c` gọi `optimizeCodeBuffer()` trước khi ghi file, theo thứ tự:

```
removeUnreachableCode  →  optimizeJumps  →  removeDeadCode
```

Thứ tự này có lý do: hai lượt đầu bỏ bớt nhãn, làm các khối cơ bản dài ra, nên lượt bỏ mã chết tìm được nhiều hơn.

## 1. Bỏ mã không đến được

**Bước 1, lúc sinh mã (`genBranch`).** Nếu cả hai vế của điều kiện là hằng thì biết trước hướng đi:

| Điều kiện | Mã sinh ra |
|---|---|
| luôn đúng | không có lệnh rẽ nhánh, chạy thẳng vào thân |
| luôn sai | `j` tới phần sau, thân không còn ai tới |

**Bước 2, sau khi sinh mã (`removeUnreachableCode`).** Bắt đầu từ `main` và từ đầu mỗi thủ tục, đi theo mọi đường chạy và đánh dấu các lệnh gặp được. Lệnh không được đánh dấu thì bỏ.

```asm
; IF DEBUG = 1 THEN CALL WRITEI(111)      với DEBUG = 0
li t0, 0
li t1, 1
bne t0, t1, L7     →    j L7
li a0, 111              L7:
li a7, 1
ecall
L7:
```

Lệnh `j L7` còn lại được kỹ thuật 2 bỏ nốt.

- Nhờ truyền hằng của v1.1, `X := 5; IF X = 5 THEN ...` cũng được nhận ra.
- Đi theo đường chạy bỏ được cả vòng lặp nằm trong đoạn chết. Nếu chỉ xét "có lệnh nào nhảy tới nhãn không" thì không đủ, vì cuối vòng lặp có lệnh nhảy về chính nhãn đầu vòng.
- Không bỏ thủ tục không được gọi, vì mỗi thủ tục đều được coi là điểm vào.

## 2. Tối ưu dòng điều khiển

`optimizeJumps` lặp lại các bước sau tới khi không còn gì thay đổi.

**Nối các goto liên tiếp (`threadJumps`).** Nếu đích của lệnh nhảy lại là một lệnh `j`, nhảy thẳng tới đích cuối. Trường hợp hay gặp là `IF ... ELSE` ở cuối thân `WHILE`:

```asm
    j L18                  j L16
    ...             →      ...
L18:
    j L16                  j L16
```

**Bỏ lệnh nhảy tới ngay lệnh kế tiếp (`removeJumpsToNext`).** Áp dụng cho cả rẽ nhánh có điều kiện, ví dụ `IF` có thân rỗng.

**Bỏ nhãn không ai nhảy tới (`removeUnusedLabels`).** Hai khối cơ bản liền nhau được gộp làm một.

Hai trường hợp được xử lý riêng:
- **Vòng lặp chỉ gồm lệnh `j`**, như `WHILE 1 = 1 DO BEGIN END`: giữ nguyên đích, để trình biên dịch không lặp vô hạn.
- **Rẽ nhánh có điều kiện** chỉ nhảy được khoảng 4096 byte, nên không nối nếu đích mới cách quá 500 lệnh.

## 3. Bỏ mã chết

`removeDeadCode` duyệt **ngược** từng khối cơ bản. Tại mỗi vị trí, nó biết:
- thanh ghi nào còn được đọc ở phía sau (`isLive`);
- ô nhớ nào chắc chắn bị ghi đè trước khi được đọc (`deadCells`).

Lệnh ghi vào một thanh ghi không còn được đọc, hoặc vào một ô nhớ sắp bị ghi đè, là lệnh thừa.

```asm
; Z := 100; Z := Y + 200
li t0, 100
la t1, Z           →    (bỏ cả 3 lệnh)
sw t0, 0(t1)
```

Duyệt ngược nên một lần là đủ: khi bỏ `sw`, hai lệnh `li` và `la` phục vụ nó cũng thành thừa và được bỏ ngay sau đó. Kỹ thuật này cũng dọn lệnh đọc `Z` còn sót của `Z * 0`.

Để không bỏ nhầm:

| Tình huống | Cách xử lý |
|---|---|
| Ranh giới khối (nhãn, lệnh nhảy, lời gọi, `ret`) | coi mọi thanh ghi và ô nhớ đều còn được đọc |
| Đọc qua con trỏ (phần tử mảng, tham biến) | có thể đọc ô bất kỳ, nên không ô nào còn là ô chết |
| Ghi qua con trỏ | không biết ghi vào đâu, không bao giờ bỏ |
| Đọc bộ nhớ qua con trỏ | không bỏ, vì chỉ số mảng sai có thể gây lỗi lúc chạy |
| Lệnh đổi `sp`, `fp`, `ra` và lệnh cất thanh ghi vào ngăn xếp | không bỏ |

Giới hạn: vì chỉ xét trong một khối cơ bản, lệnh gán thừa ở cuối khối vẫn được giữ, kể cả khi khối sau ghi đè ngay.

## Chương trình test: `tests/v12.kpl`

Mỗi phần của chương trình ứng với một kỹ thuật, chú thích bên phải là kết quả mong đợi. Các số 111, 222, 333, 444 nằm trong mã không đến được, nên không được xuất hiện trong kết quả hay trong file `.asm`. Phần 3 có một trường hợp **không được bỏ**: `A(. 0 .) := 1` trông như bị ghi đè nhưng được đọc qua `A(. Y .)`.

```bash
make
./kplc tests/v12.kpl run/v12.asm
java -jar rars1_6.jar nc run/v12.asm      # rars1_6.jar có ở nhánh AI-v2 và main
```

Kết quả, giống hệt v1 và v1.1:

```
1 2 0 1 -1 0 0 200 9 3      (mỗi số một dòng)
```

Số lệnh trong file `.asm` sau khi thêm lần lượt từng kỹ thuật:

| Bản | Tổng số lệnh | Lệnh nhảy, rẽ nhánh | Nhãn `L` | `lw` | `sw` |
|---|---|---|---|---|---|
| v1.1 | 229 | 20 | 21 | 28 | 25 |
| + Bỏ mã không đến được | 193 | 15 | 17 | 26 | 23 |
| + Tối ưu dòng điều khiển | 188 | 10 | 10 | 26 | 23 |
| + Bỏ mã chết (v1.2) | 181 | 10 | 10 | 24 | 21 |

Số lệnh đếm theo dòng trong `.asm`, chưa tính nhãn và việc RARS tách giả lệnh như `la` thành 2 lệnh máy.
