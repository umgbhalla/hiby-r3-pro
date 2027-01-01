// hbc3000_set_jtag_io @ 8040bbf0


void hbc3000_set_jtag_io(undefined4 param_1,undefined4 param_2,undefined4 param_3,undefined4 param_4
                        )

{
  DAT_807812c0 = param_1;
  DAT_807812c4 = param_2;
  DAT_807812c8 = param_3;
  DAT_807812cc = param_4;
  DAT_807812d0 = 0xb0010000;
  return;
}

