#include "EnableAssertions.h"
#include "ui/Locale.h"
#include <cassert>
#include <string_view>
#include <cstdio>
int main() {
 using namespace xv::i18n;
 chinese=false;
 assert(std::string_view(tr("File"))=="File");
 assert(std::string_view(tr("Traditional Chinese"))=="Traditional Chinese");
 chinese=true;
 assert(std::string_view(tr("File"))=="檔案");
 assert(std::string_view(tr("Language"))=="語言");
 assert(std::string_view(tr("Taiwan"))=="台灣");
 assert(std::string_view(tr("Camera zoom"))=="攝影機變焦");
 assert(std::string_view(tr("not in the map"))=="not in the map");
 char b[256]; std::snprintf(b,sizeof b,tr("%zu clips, %s to %s"),size_t(5),"A","B");
 assert(std::string_view(b)=="5 段影片，A 至 B");
 assert(std::string_view(tr("Pause all"))=="全部暫停");
 assert(std::string_view(tr("Play all"))=="全部播放");
 std::snprintf(b,sizeof b,tr("Battery %d%%"),7);
 assert(std::string_view(b)=="電量 7%");
 std::snprintf(b,sizeof b,tr("Asleep; ringing the doorbell wakes it. Retrying in %ds"),60);
 assert(std::string_view(b)=="貓眼休眠中，按門鈴可喚醒。60 秒後重試");
 assert(std::string_view(tr("Standby"))=="待機");
 std::snprintf(b,sizeof b,tr("Backup %d%%"),99);
 assert(std::string_view(b)=="小電池 99%");
 assert(std::string_view(tr("Main battery out"))=="大電池未裝");
 chinese=false;
 assert(std::string_view(tr("Camera zoom"))=="Camera zoom");
 assert(std::string_view(tr("Save clip"))=="Save clip");
}
