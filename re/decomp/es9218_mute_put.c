// es9218_mute_put @ 804054b4


undefined4 es9218_mute_put(int param_1,int param_2)

{
  char *pcVar1;
  int iVar2;
  
  iVar2 = *(int *)(param_2 + 0x48);
  dev_get_drvdata(*(undefined4 *)(*(int *)(param_1 + 0x60) + 0xc));
  if (iVar2 == 0) {
    pcVar1 = s_unmute_80679450;
  }
  else {
    pcVar1 = s_amp_mute_80613540 + 4;
  }
  printk(s__R3PRO_es9218_mute_put__s_80679458,pcVar1);
  return 0;
}

