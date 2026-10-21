#define VELIB_EXPECTED_TRACKING_NR 11

/* Only the item tree is needed to test the library, no D-Bus connection */
#define CFG_WITH_VE_ITEM 1
#define CFG_WITH_ITEM_UTILS 1
#define CFG_WITH_FLOAT 1
#define CFG_WITH_STRING 1
#define CFG_WITH_VARIANT 1
#define CFG_WITH_VARIANT_PRINT 1
#define CFG_VARIANT_HEAP 1
