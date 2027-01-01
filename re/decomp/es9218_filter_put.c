// es9218_filter_put @ 80405564


undefined4 es9218_filter_put(int param_1,int param_2)

{
  int iVar1;
  undefined4 uVar2;
  uint uVar3;
  int iVar4;
  
  iVar4 = *(int *)(param_1 + 0x60);
  uVar3 = *(uint *)(param_2 + 0x48);
  iVar1 = dev_get_drvdata(*(undefined4 *)(iVar4 + 0xc));
  uVar2 = 0xffffffea;
  if (uVar3 < 8) {
    *(uint *)(iVar1 + 8) = uVar3;
    es9218_snd_soc_update_bits(iVar4,7,0xe0,uVar3 << 5);
    uVar2 = 0;
  }
  return uVar2;
}

