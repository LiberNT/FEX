%ifdef CONFIG
{
  "RegData": {
    "MM7":  ["0xC000000000000000", "0xFFFF"],
    "MM6":  ["0x8000000000000000", "0xFFFF"],
    "MM5":  ["0x8000000000000000", "0x7FFF"],
    "MM4":  ["0xC000000000000000", "0xFFFF"],
    "MM3":  ["0x8000000000000000", "0x7FFF"],
    "RAX":  "1"
  }
}
%endif

fld tword [rel .one]
fld tword [rel .neg_one]
fyl2x

fld tword [rel .one]
fld tword [rel .zero]
fyl2x

fld tword [rel .neg_one]
fld tword [rel .zero]
fyl2x

fld tword [rel .zero]
fld tword [rel .zero]
fyl2x

fld tword [rel .one]
fld tword [rel .pos_inf]
fyl2x

fstsw ax
and rax, 1

hlt

align 8
.one:
  dt 1.0
  dq 0
.neg_one:
  dt -1.0
  dq 0
.zero:
  dt 0.0
  dq 0
.pos_inf:
  dq 0x8000000000000000
  dw 0x7FFF
  dq 0
