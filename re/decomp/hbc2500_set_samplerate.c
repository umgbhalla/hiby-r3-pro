// hbc2500_set_samplerate @ 8040c448


undefined4 hbc2500_set_samplerate(int param_1)

{
  byte bVar1;
  int iVar2;
  uint uVar3;
  char *pcVar4;
  uint uVar5;
  int *piVar6;
  int iVar7;
  
  if (DAT_807812ec == '\0') {
    pcVar4 = s_wme_bss_disable_8065a0cc + 8;
  }
  else {
    pcVar4 = s_aec_enable_80614adc + 4;
  }
  printk(s__HBC3K___s_samplerate____d_spdif_8067c040,s_hbc2500_set_samplerate_805b869c,param_1,
         pcVar4);
  if (DAT_807812ec != '\0') {
    piVar6 = (int *)0x805b8934;
    uVar5 = 1;
    iVar7 = 0xb;
    goto LAB_8040c5e4;
  }
  switch(DAT_806dbc58 + -1) {
  case '\0':
    piVar6 = (int *)0x805b871c;
    uVar5 = 4;
    goto LAB_8040c598;
  case '\x01':
    piVar6 = (int *)0x805b8784;
    break;
  case '\x02':
  default:
    piVar6 = (int *)0x805b86b4;
LAB_8040c554:
    uVar5 = 3;
    uVar3 = 7;
    goto LAB_8040c55c;
  case '\x03':
    piVar6 = (int *)0x805b87ec;
    break;
  case '\x04':
    piVar6 = (int *)0x805b8854;
    goto LAB_8040c554;
  case '\x05':
    uVar5 = 2;
    piVar6 = &DAT_805b88bc;
    if (DAT_807812e5 != '\x01') {
      uVar5 = 6;
    }
    iVar7 = 0xf;
    goto LAB_8040c59c;
  }
  uVar5 = 2;
  uVar3 = 6;
LAB_8040c55c:
  if (DAT_807812e5 != '\x01') {
    uVar5 = uVar3;
  }
LAB_8040c598:
  iVar7 = 0xd;
LAB_8040c59c:
  if ((param_1 - 32000U < 0xb3b01) && (uVar5 = 5, DAT_807812e5 == '\x01')) {
    uVar5 = 0;
  }
LAB_8040c5e4:
  DAT_806dbc5c = param_1;
  printk(s__HBC3K__imode____d_cfg_count__d_c_8067c068,uVar5,iVar7,DAT_806dbc58);
  iVar2 = 0;
  do {
    iVar2 = iVar2 + 1;
    if (*piVar6 == param_1) {
      bVar1 = *(byte *)(piVar6 + 1);
LAB_8040c620:
      uVar5 = (bVar1 & 3) << 10 | (*(byte *)((int)piVar6 + 6) & 3) << 7 |
              ((int)*(char *)((int)piVar6 + 5) & 0x7fU) << 9 |
              (*(byte *)((int)piVar6 + 7) & 0xf) << 3 | uVar5;
      hbc2500_stop();
      hbc3000_spi_write(uVar5);
      hbc2500_start();
      printk(s__HBC3K___s_samplerate__d_0x_04x_E_8067c098,s_hbc2500_set_samplerate_805b869c,*piVar6,
             uVar5);
      return 0;
    }
    if (iVar7 <= iVar2) {
      bVar1 = *(byte *)(piVar6 + 1);
      goto LAB_8040c620;
    }
    piVar6 = piVar6 + 2;
  } while( true );
}

