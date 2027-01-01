// jzfb_irq_handler @ 8022e0a0


undefined4 jzfb_irq_handler(undefined4 param_1,int param_2)

{
  uint uVar1;
  int iVar2;
  
  iVar2 = *(int *)(param_2 + 0x60);
  uVar1 = *(uint *)(iVar2 + 0x34);
  if ((uVar1 & 0x20) != 0) {
    if (DAT_807785ac < 2) {
      (&DAT_8077859c)[DAT_807785ac + 2] = 0;
    }
    *(uint *)(iVar2 + 0x34) = uVar1 & 0xffffffdf;
  }
  if ((uVar1 & 8) != 0) {
    *(uint *)(*(int *)(param_2 + 0x60) + 0x34) = uVar1 & 0xfffffff7;
    iVar2 = *(int *)(param_2 + 0xc);
    *(int *)(param_2 + 0xc) = iVar2 + 1;
    if (100 < iVar2) {
      *(undefined4 *)(param_2 + 0xc) = 0;
      *(uint *)(*(int *)(param_2 + 0x60) + 0x30) =
           *(uint *)(*(int *)(param_2 + 0x60) + 0x30) & 0xfffff7ff;
      dev_err(*(undefined4 *)(param_2 + 0x58),s_disable_OFU_irq_8063c550);
      return 1;
    }
  }
  return 1;
}

