// wow-tofuworld-buff-vendor: script loader. Deployed as mod-tofu-buff-vendor.
// The core calls Add<folder name with '-' replaced by '_'>Scripts() for each module folder in C:\azerothcore\modules.

void AddSC_tofu_buff_vendor();
void AddSC_tofu_buff_vendor_twink_items();

void Addmod_tofu_buff_vendorScripts()
{
    AddSC_tofu_buff_vendor();
    AddSC_tofu_buff_vendor_twink_items();
}
