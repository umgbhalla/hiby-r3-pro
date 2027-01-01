// es9218_regmap_register_patch @ 80404fa0


int es9218_regmap_register_patch(undefined4 param_1,undefined4 *param_2,int param_3)

{
  int iVar1;
  undefined4 *puVar2;
  int iVar3;
  
  if (DAT_80780fe0 == 0) {
    iVar1 = 0;
  }
  else {
    iVar1 = 0;
    iVar3 = 0;
    puVar2 = param_2;
    while ((iVar3 < param_3 && (iVar1 == 0))) {
      iVar3 = iVar3 + 1;
      iVar1 = es9218_base_i2c_write_reg
                        (*(undefined4 *)(DAT_80780fe0 + 4),*puVar2,*(undefined1 *)(puVar2 + 1));
      puVar2 = puVar2 + 2;
    }
    if (*(int *)(DAT_80780fe0 + 0x58) == 1) {
      iVar3 = 0;
      while ((iVar3 < param_3 && (iVar1 == 0))) {
        iVar3 = iVar3 + 1;
        iVar1 = es9218_base_i2c_write_reg
                          (*(undefined4 *)(DAT_80780fe0 + 8),*param_2,*(undefined1 *)(param_2 + 1));
        param_2 = param_2 + 2;
      }
    }
  }
  return iVar1;
}

