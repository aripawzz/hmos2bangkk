const char *GetChipType(void) { return "sec"; }
const char *GetChipTypeByService(void) { return "sec"; }
const char *GetNfcHalFuncNameSuffix(const char *chipType) { (void)chipType; return ""; }
void CheckFirmwareUpdate(void) {}
void UpdateNfcOpenStatus(const void *s) { (void)s; }
int CheckBundleNamePermission(void) { return 1; }
int CheckNfcBootloaderStatus(void) { return 0; }
int DoEseRecover(void) { return 0; }
int IsSystemUid(void) { return 1; }
