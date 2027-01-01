// hbc2500_set_input_select @ 8040ca80


undefined4 hbc2500_set_input_select(char *param_1)

{
  bool bVar1;
  char cVar2;
  char *pcVar3;
  char *pcVar4;
  char cVar5;
  
  printk(s__HBC3K___s__s_8067c124,s_hbc2500_set_input_select_805b89b0,param_1);
  pcVar4 = &DAT_8067c134;
  cVar5 = *param_1;
  pcVar3 = param_1;
  do {
    cVar2 = *pcVar4;
    pcVar3 = pcVar3 + 1;
    pcVar4 = pcVar4 + 1;
    if (cVar2 != cVar5) goto LAB_8040cad4;
    bVar1 = cVar5 != '\0';
    cVar5 = *pcVar3;
  } while (bVar1);
  cVar5 = cVar2;
LAB_8040cad4:
  if (cVar5 == cVar2) {
    DAT_807812e8 = DAT_807812e8 & 0xfe7f;
  }
  else {
    pcVar4 = &DAT_8067c138;
    cVar5 = *param_1;
    pcVar3 = param_1;
    do {
      cVar2 = *pcVar4;
      pcVar3 = pcVar3 + 1;
      pcVar4 = pcVar4 + 1;
      if (cVar2 != cVar5) goto LAB_8040cb18;
      bVar1 = cVar5 != '\0';
      cVar5 = *pcVar3;
    } while (bVar1);
    cVar5 = cVar2;
LAB_8040cb18:
    if (cVar5 == cVar2) {
      DAT_807812e8 = DAT_807812e8 & 0xfe7f | 0x80;
    }
    else {
      pcVar3 = &DAT_8067c144;
      cVar5 = *param_1;
      do {
        cVar2 = *pcVar3;
        param_1 = param_1 + 1;
        pcVar3 = pcVar3 + 1;
        if (cVar2 != cVar5) goto LAB_8040cb58;
        bVar1 = cVar5 != '\0';
        cVar5 = *param_1;
      } while (bVar1);
      cVar5 = cVar2;
LAB_8040cb58:
      if (cVar5 == cVar2) {
        DAT_807812e8 = DAT_807812e8 & 0xfe7f | 0x100;
      }
    }
  }
  DAT_807812e8 = DAT_807812e8 | 0xc00;
  hbc3000_spi_write(DAT_807812e8);
  return 0;
}

