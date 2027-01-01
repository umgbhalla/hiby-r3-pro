// es9218_dop_enable_put @ 80405508


undefined4 es9218_dop_enable_put(int param_1,int param_2)

{
  int *piVar1;
  uint uVar2;
  
  uVar2 = (uint)(*(int *)(param_2 + 0x48) != 0);
  piVar1 = (int *)dev_get_drvdata(*(undefined4 *)(*(int *)(param_1 + 0x60) + 0xc));
  es9218_regmap_update_bits(*(undefined4 *)(*piVar1 + 0xc),6,8,uVar2 << 3);
  piVar1[0xb] = uVar2;
  return 0;
}

