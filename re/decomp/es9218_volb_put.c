// es9218_volb_put @ 804055c4


undefined4 es9218_volb_put(int param_1,int param_2)

{
  int *piVar1;
  int iVar2;
  int iVar3;
  
  iVar3 = *(int *)(param_1 + 0x60);
  iVar2 = *(int *)(param_2 + 0x48);
  piVar1 = (int *)dev_get_drvdata(*(undefined4 *)(iVar3 + 0xc));
  piVar1[4] = iVar2;
  *(int *)(*piVar1 + 0x6c) = iVar2;
  if (*(int *)(*piVar1 + 0x70) == 0) {
    es9218_snd_soc_write(iVar3,0x10,iVar2);
  }
  return 0;
}

