// hbc2500_port_init @ 8001211c


undefined4 hbc2500_port_init(void)

{
  int iVar1;
  
  iVar1 = gpio_request(0x2b,s_HBC2500_PWR_80613438);
  if (iVar1 == 0) {
    gpio_direction_output(0x2b,0);
  }
  else {
    printk(s_Request_GPIO_HBC2500_PWR_fail_80613444);
  }
  iVar1 = gpio_request(0x48,s_HBC2500_PWR_1V2_80613464);
  if (iVar1 == 0) {
    gpio_direction_output(0x48,0);
  }
  else {
    printk(s_Request_GPIO_HBC2500_PWR_1V2_fai_80613474);
  }
  return 0;
}

