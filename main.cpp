#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <sstream>
#include <vector>
#include <string>

#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/Sysmodule.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>

#define GRAPHICS_USES_FONT
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "graphics.h"
#include "libjbc/libjbc.h"

std::stringstream debugLogStream;

#ifndef ORBIS_SYSMODULE_NET
#define ORBIS_SYSMODULE_NET 0x001C
#endif
#ifndef ORBIS_SYSMODULE_PAD
#define ORBIS_SYSMODULE_PAD 0x0002
#endif

#define SCREEN_WIDTH  1920
#define SCREEN_HEIGHT 1080
#define SCREEN_DEPTH  4
#define FTP_PORT      2121
#define BUFFER_SIZE   131072

struct SaveEntry {
    std::string titleId;
    std::string gameName;
    uint64_t sizeBytes;
    std::string dateStr;
    uint32_t* iconPixels;
    int iconW;
    int iconH;
};

Scene2D* scene = nullptr;
FT_Face fontTitle = nullptr, fontMed = nullptr, fontSmall = nullptr, fontTiny = nullptr;

void drawTextTTF(FT_Face face, int x, int y, const char* text, Color fg, Color bg) {
    if (!scene || !face || !text) return;
    int penX = x;
    int baseY = y + (int)(face->size->metrics.ascender >> 6);
    for (size_t i = 0; text[i]; i++) {
        unsigned char c = (unsigned char)text[i];
        if (FT_Load_Char(face, c, FT_LOAD_RENDER)) continue;
        FT_GlyphSlot g = face->glyph;
        int gx = penX + g->bitmap_left;
        int gy = baseY - g->bitmap_top;
        for (unsigned int row = 0; row < g->bitmap.rows; row++) {
            for (unsigned int col = 0; col < g->bitmap.width; col++) {
                uint8_t a = g->bitmap.buffer[row * g->bitmap.pitch + col];
                if (a > 30) {
                    Color px = {
                        (uint8_t)((fg.r * a + bg.r * (255 - a)) / 255),
                        (uint8_t)((fg.g * a + bg.g * (255 - a)) / 255),
                        (uint8_t)((fg.b * a + bg.b * (255 - a)) / 255)
                    };
                    scene->DrawPixel(gx + (int)col, gy + (int)row, px);
                }
            }
        }
        penX += (g->advance.x >> 6);
    }
}

void drawRoundRect(int x, int y, int w, int h, int r, Color col) {
    if (!scene || w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    scene->DrawRectangle(x + r, y, w - 2 * r, h, col);
    scene->DrawRectangle(x, y + r, r, h - 2 * r, col);
    scene->DrawRectangle(x + w - r, y + r, r, h - 2 * r, col);
    for (int dy = 0; dy < r; dy++) {
        for (int dx = 0; dx < r; dx++) {
            int ox = r - dx, oy = r - dy;
            if (ox * ox + oy * oy <= r * r) {
                scene->DrawPixel(x + dx, y + dy, col);
                scene->DrawPixel(x + w - 1 - dx, y + dy, col);
                scene->DrawPixel(x + dx, y + h - 1 - dy, col);
                scene->DrawPixel(x + w - 1 - dx, y + h - 1 - dy, col);
            }
        }
    }
}

void drawRoundCard(int x, int y, int w, int h, int r, int border, Color fill, Color stroke) {
    drawRoundRect(x, y, w, h, r, stroke);
    drawRoundRect(x + border, y + border, w - 2 * border, h - 2 * border, (r > border) ? (r - border) : 0, fill);
}

void drawCircle(int cx, int cy, int r, Color col) {
    if (!scene) return;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r) scene->DrawPixel(cx + dx, cy + dy, col);
        }
    }
}

std::string parseParamSfoTitle(const char* sfoPath, const std::string& fallback) {
    FILE* f = fopen(sfoPath, "rb");
    if (!f) return fallback;
    uint8_t hdr[20];
    if (fread(hdr, 1, 20, f) != 20 || hdr[0] != 0x00 || hdr[1] != 'P' || hdr[2] != 'S' || hdr[3] != 'F') {
        fclose(f); return fallback;
    }
    uint32_t keyOff = *(uint32_t*)(hdr + 8);
    uint32_t valOff = *(uint32_t*)(hdr + 12);
    uint32_t count  = *(uint32_t*)(hdr + 16);
    for (uint32_t i = 0; i < count && i < 64; i++) {
        uint8_t idx[16];
        fseek(f, 20 + i * 16, SEEK_SET);
        if (fread(idx, 1, 16, f) != 16) break;
        uint16_t kRel = *(uint16_t*)(idx + 0);
        uint32_t vLen = *(uint32_t*)(idx + 4);
        uint32_t vRel = *(uint32_t*)(idx + 12);
        char key[64] = {0};
        fseek(f, keyOff + kRel, SEEK_SET);
        fread(key, 1, sizeof(key) - 1, f);
        if (strcmp(key, "TITLE") == 0 && vLen > 0 && vLen < 256) {
            char val[256] = {0};
            fseek(f, valOff + vRel, SEEK_SET);
            fread(val, 1, vLen, f);
            fclose(f);
            if (strlen(val) > 0) {
                std::string clean;
                for (size_t k = 0; val[k]; k++) {
                    unsigned char uc = (unsigned char)val[k];
                    if (uc >= 32 && uc <= 126) clean += (char)uc;
                }
                return clean.empty() ? fallback : clean;
            }
            return fallback;
        }
    }
    fclose(f);
    return fallback;
}

uint64_t getDirSizeRecursive(const char* path) {
    uint64_t total = 0;
    DIR* dir = opendir(path);
    if (!dir) return 0;
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", path, entry->d_name);
        struct stat st{};
        if (stat(full, &st) == 0) {
            if (S_ISDIR(st.st_mode)) total += getDirSizeRecursive(full);
            else total += (uint64_t)st.st_size;
        }
    }
    closedir(dir);
    return total;
}

void formatSize(uint64_t bytes, char* out, size_t len) {
    if (bytes >= 1024ULL * 1024ULL * 1024ULL)
        snprintf(out, len, "%.1f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    else if (bytes >= 1024ULL * 1024ULL)
        snprintf(out, len, "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024ULL)
        snprintf(out, len, "%llu KB", (unsigned long long)(bytes / 1024ULL));
    else
        snprintf(out, len, "%llu B", (unsigned long long)bytes);
}

void getPS4IpAddress(char* ipOut, size_t len) {
    sceNetCtlInit();
    OrbisNetCtlInfo info{};
    if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) == 0 && strlen(info.ip_address) > 0)
        snprintf(ipOut, len, "%s", info.ip_address);
    else
        snprintf(ipOut, len, "Offline");
}

bool detectUsbMount(std::string& outMount, std::string& outLabel, double& outFreeGB) {
    struct stat rootSt{};
    stat("/mnt", &rootSt);
    const char* mounts[3] = { "/mnt/usb0", "/mnt/usb1", "/mnt/ext0" };
    const char* labels[3] = { "USB0", "USB1", "EXT0" };
    for (int i = 0; i < 3; i++) {
        struct stat st{};
        if (stat(mounts[i], &st) == 0 && S_ISDIR(st.st_mode) && st.st_dev != rootSt.st_dev) {
            outMount = mounts[i];
            outLabel = labels[i];
            uint8_t sfsBuf[512] = {0};
            if (syscall(396, mounts[i], sfsBuf) == 0) {
                uint64_t bsize = *(uint64_t*)(sfsBuf + 8);
                uint64_t bfree = *(uint64_t*)(sfsBuf + 32);
                int64_t bavail = *(int64_t*)(sfsBuf + 40);
                if (bsize == 0 || bsize > 1048576) bsize = *(uint64_t*)(sfsBuf + 16);
                uint64_t blocks = (bavail > 0) ? (uint64_t)bavail : bfree;
                if (bsize > 0 && blocks > 0)
                    outFreeGB = ((double)blocks * (double)bsize) / (1024.0 * 1024.0 * 1024.0);
                else
                    outFreeGB = 0.0;
            } else {
                outFreeGB = 0.0;
            }
            return true;
        }
    }
    outMount = "/mnt/usb0";
    outLabel = "USB0";
    outFreeGB = 0.0;
    return false;
}


void loadGameIconAndTitle(const char* savePath, SaveEntry& se) {
    se.iconPixels = nullptr;
    se.iconW = 0;
    se.iconH = 0;

    std::string sp(savePath);
    std::string userRoot = sp;
    size_t pos = sp.find("/savedata/");
    if (pos != std::string::npos) userRoot = sp.substr(0, pos);

    char iconPaths[4][512];
    snprintf(iconPaths[0], sizeof(iconPaths[0]), "%s/savedata_meta/%s/icon0.png", userRoot.c_str(), se.titleId.c_str());
    snprintf(iconPaths[1], sizeof(iconPaths[1]), "/user/appmeta/%s/icon0.png", se.titleId.c_str());
    snprintf(iconPaths[2], sizeof(iconPaths[2]), "/system_data/priv/appmeta/%s/icon0.png", se.titleId.c_str());
    snprintf(iconPaths[3], sizeof(iconPaths[3]), "%s/sce_sys/icon0.png", savePath);

    for (int p = 0; p < 4; p++) {
        int w = 0, h = 0, ch = 0;
        unsigned char* img = stbi_load(iconPaths[p], &w, &h, &ch, 4);
        if (img && w > 0 && h > 0) {
            int tw = 114, th = 112;
            se.iconPixels = (uint32_t*)malloc(tw * th * sizeof(uint32_t));
            se.iconW = tw;
            se.iconH = th;
            for (int y = 0; y < th; y++) {
                int sy = (y * h) / th;
                for (int x = 0; x < tw; x++) {
                    int sx = (x * w) / tw;
                    unsigned char* px = img + (sy * w + sx) * 4;
                    se.iconPixels[y * tw + x] = (px[0] << 16) | (px[1] << 8) | px[2];
                }
            }
            stbi_image_free(img);
            break;
        }
    }

    if (se.gameName == se.titleId) {
        char appSfo1[512], appSfo2[512];
        snprintf(appSfo1, sizeof(appSfo1), "/user/appmeta/%s/param.sfo", se.titleId.c_str());
        snprintf(appSfo2, sizeof(appSfo2), "/system_data/priv/appmeta/%s/param.sfo", se.titleId.c_str());
        se.gameName = parseParamSfoTitle(appSfo1, se.titleId);
        if (se.gameName == se.titleId) se.gameName = parseParamSfoTitle(appSfo2, se.titleId);
    }
}

std::vector<SaveEntry> scanSaveEntries(std::string& outSaveBasePath, uint64_t& outTotalBytes) {
    std::vector<SaveEntry> list;
    outTotalBytes = 0;
    outSaveBasePath = "/user/home";

    DIR* homeDir = opendir("/user/home");
    if (!homeDir) return list;

    struct dirent* userEntry;
    while ((userEntry = readdir(homeDir)) != NULL) {
        if (userEntry->d_name[0] == '.') continue;
        char candidate[512];
        snprintf(candidate, sizeof(candidate), "/user/home/%s/savedata", userEntry->d_name);
        DIR* saveDir = opendir(candidate);
        if (saveDir) {
            outSaveBasePath = candidate;
            struct dirent* gameEntry;
            while ((gameEntry = readdir(saveDir)) != NULL) {
                if (gameEntry->d_name[0] == '.' || strncmp(gameEntry->d_name, "sce_", 4) == 0) continue;
                char gamePath[1024], sfoPath[1024];
                snprintf(gamePath, sizeof(gamePath), "%s/%s", candidate, gameEntry->d_name);
                struct stat st{};
                if (stat(gamePath, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

                snprintf(sfoPath, sizeof(sfoPath), "%s/sce_sys/param.sfo", gamePath);
                SaveEntry se;
                se.titleId = gameEntry->d_name;
                se.gameName = parseParamSfoTitle(sfoPath, se.titleId);
                se.sizeBytes = getDirSizeRecursive(gamePath);
                outTotalBytes += se.sizeBytes;

                char tbuf[64] = "2026-12-17 02:00";
                struct tm* tmInfo = localtime(&st.st_mtime);
                if (tmInfo) strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M", tmInfo);
                se.dateStr = tbuf;
                loadGameIconAndTitle(gamePath, se);
                list.push_back(se);
            }
            closedir(saveDir);
        }
    }
    closedir(homeDir);
    return list;
}

bool ftpRunning = false;
bool transferActive = false;
bool backupCompleteBadge = false;
float transferProgress = 0.0f;
uint64_t transferDoneBytes = 0, transferTotalBytes = 0;
char statusMessage[256] = "Ready. Use D-Pad to select an action and press X.";

struct TransferJob {
    bool isRestore;
    bool isAll;
    std::string srcPath;
    std::string dstPath;
    std::string label;
    std::string usbName;
};

void sendResponse(int sock, const char* msg) { send(sock, msg, strlen(msg), 0); }

void* ftpClientHandler(void* arg) {
    jbc_cred cred; jbc_get_cred(&cred); jbc_jailbreak_cred(&cred); jbc_set_cred(&cred);
    int clientSock = *(int*)arg;
    free(arg);

    char* buf = (char*)malloc(8192);
    char cwd[1024] = "/";
    int dataSock = -1, pasvServerSock = -1;
    sendResponse(clientSock, "220 SorbilitySaveFTP PS4 Ready\r\n");

    while (ftpRunning && buf) {
        memset(buf, 0, 8192);
        int len = recv(clientSock, buf, 8191, 0);
        if (len <= 0) break;
        char* end = strpbrk(buf, "\r\n");
        if (end) *end = '\0';

        if (strncmp(buf, "USER", 4) == 0) sendResponse(clientSock, "331 Anonymous login ok\r\n");
        else if (strncmp(buf, "PASS", 4) == 0) sendResponse(clientSock, "230 Login successful\r\n");
        else if (strncmp(buf, "SYST", 4) == 0) sendResponse(clientSock, "215 UNIX Type: L8\r\n");
        else if (strncmp(buf, "FEAT", 4) == 0) sendResponse(clientSock, "211-Features:\r\n PASV\r\n SIZE\r\n UTF8\r\n211 End\r\n");
        else if (strncmp(buf, "OPTS", 4) == 0 || strncmp(buf, "NOOP", 4) == 0) sendResponse(clientSock, "200 OK\r\n");
        else if (strncmp(buf, "PWD", 3) == 0 || strncmp(buf, "XPWD", 4) == 0) {
            char resp[1200]; snprintf(resp, sizeof(resp), "257 \"%s\" is current directory\r\n", cwd);
            sendResponse(clientSock, resp);
        } else if (strncmp(buf, "TYPE", 4) == 0 || strncmp(buf, "MODE", 4) == 0 || strncmp(buf, "STRU", 4) == 0) {
            sendResponse(clientSock, "200 Type set\r\n");
        } else if (strncmp(buf, "CDUP", 4) == 0) {
            if (strcmp(cwd, "/") != 0) {
                char* sl = strrchr(cwd, '/');
                if (sl == cwd) cwd[1] = '\0';
                else if (sl) *sl = '\0';
            }
            sendResponse(clientSock, "250 Directory changed\r\n");
        } else if (strncmp(buf, "CWD", 3) == 0) {
            char* path = buf + 4;
            if (strcmp(path, "..") == 0) {
                if (strcmp(cwd, "/") != 0) {
                    char* sl = strrchr(cwd, '/');
                    if (sl == cwd) cwd[1] = '\0';
                    else if (sl) *sl = '\0';
                }
            } else if (path[0] == '/') {
                strncpy(cwd, path, sizeof(cwd) - 1);
            } else {
                if (strcmp(cwd, "/") != 0) strncat(cwd, "/", sizeof(cwd) - strlen(cwd) - 1);
                strncat(cwd, path, sizeof(cwd) - strlen(cwd) - 1);
            }
            if (strlen(cwd) > 1 && cwd[strlen(cwd) - 1] == '/') cwd[strlen(cwd) - 1] = '\0';
            sendResponse(clientSock, "250 Directory changed\r\n");
        } else if (strncmp(buf, "SIZE", 4) == 0) {
            char fullPath[1200];
            if (buf[5] == '/') snprintf(fullPath, sizeof(fullPath), "%s", buf + 5);
            else snprintf(fullPath, sizeof(fullPath), "%s/%s", strcmp(cwd, "/") == 0 ? "" : cwd, buf + 5);
            struct stat st{};
            if (stat(fullPath, &st) == 0 && !S_ISDIR(st.st_mode)) {
                char resp[128]; snprintf(resp, sizeof(resp), "213 %lld\r\n", (long long)st.st_size);
                sendResponse(clientSock, resp);
            } else sendResponse(clientSock, "550 File not found\r\n");
        } else if (strncmp(buf, "MKD", 3) == 0) {
            char fullPath[1200];
            if (buf[4] == '/') snprintf(fullPath, sizeof(fullPath), "%s", buf + 4);
            else snprintf(fullPath, sizeof(fullPath), "%s/%s", strcmp(cwd, "/") == 0 ? "" : cwd, buf + 4);
            mkdir(fullPath, 0777);
            sendResponse(clientSock, "257 Directory created\r\n");
        } else if (strncmp(buf, "DELE", 4) == 0) {
            char fullPath[1200];
            if (buf[5] == '/') snprintf(fullPath, sizeof(fullPath), "%s", buf + 5);
            else snprintf(fullPath, sizeof(fullPath), "%s/%s", strcmp(cwd, "/") == 0 ? "" : cwd, buf + 5);
            unlink(fullPath);
            sendResponse(clientSock, "250 File deleted\r\n");
        } else if (strncmp(buf, "PASV", 4) == 0) {
            if (pasvServerSock >= 0) { close(pasvServerSock); pasvServerSock = -1; }
            pasvServerSock = socket(AF_INET, SOCK_STREAM, 0);
            struct sockaddr_in pasvAddr{};
            pasvAddr.sin_family = AF_INET; pasvAddr.sin_addr.s_addr = INADDR_ANY; pasvAddr.sin_port = 0;
            bind(pasvServerSock, (struct sockaddr*)&pasvAddr, sizeof(pasvAddr));
            listen(pasvServerSock, 1);
            socklen_t addrLen = sizeof(pasvAddr);
            getsockname(pasvServerSock, (struct sockaddr*)&pasvAddr, &addrLen);
            uint16_t port = ntohs(pasvAddr.sin_port);
            struct sockaddr_in localAddr{}; socklen_t localLen = sizeof(localAddr);
            getsockname(clientSock, (struct sockaddr*)&localAddr, &localLen);
            uint8_t* ip = (uint8_t*)&localAddr.sin_addr.s_addr;
            char resp[128];
            snprintf(resp, sizeof(resp), "227 Entering Passive Mode (%d,%d,%d,%d,%d,%d)\r\n", ip[0], ip[1], ip[2], ip[3], port >> 8, port & 0xFF);
            sendResponse(clientSock, resp);
        } else if (strncmp(buf, "LIST", 4) == 0 || strncmp(buf, "NLST", 4) == 0) {
            if (pasvServerSock < 0) { sendResponse(clientSock, "425 Use PASV first\r\n"); continue; }
            sendResponse(clientSock, "150 Opening data connection\r\n");
            struct sockaddr_in dataAddr{}; socklen_t dataLen = sizeof(dataAddr);
            dataSock = accept(pasvServerSock, (struct sockaddr*)&dataAddr, &dataLen);
            if (dataSock >= 0) {
                DIR* d = opendir(cwd);
                if (d) {
                    struct dirent* entry;
                    while ((entry = readdir(d)) != NULL) {
                        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
                        char line[512], fullPath[1200];
                        snprintf(fullPath, sizeof(fullPath), "%s/%s", strcmp(cwd, "/") == 0 ? "" : cwd, entry->d_name);
                        struct stat st{}; stat(fullPath, &st);
                        if (strncmp(buf, "NLST", 4) == 0) snprintf(line, sizeof(line), "%s\r\n", entry->d_name);
                        else snprintf(line, sizeof(line), "%crwxr-xr-x 1 root root %lld Jan 01 00:00 %s\r\n", S_ISDIR(st.st_mode) ? 'd' : '-', (long long)st.st_size, entry->d_name);
                        send(dataSock, line, strlen(line), 0);
                    }
                    closedir(d);
                }
                close(dataSock); dataSock = -1;
            }
            close(pasvServerSock); pasvServerSock = -1;
            sendResponse(clientSock, "226 Transfer complete\r\n");
        } else if (strncmp(buf, "RETR", 4) == 0) {
            if (pasvServerSock < 0) { sendResponse(clientSock, "425 Use PASV first\r\n"); continue; }
            char fullPath[1200];
            if (buf[5] == '/') snprintf(fullPath, sizeof(fullPath), "%s", buf + 5);
            else snprintf(fullPath, sizeof(fullPath), "%s/%s", strcmp(cwd, "/") == 0 ? "" : cwd, buf + 5);
            FILE* f = fopen(fullPath, "rb");
            if (!f) { close(pasvServerSock); pasvServerSock = -1; sendResponse(clientSock, "550 File not found\r\n"); }
            else {
                sendResponse(clientSock, "150 Opening binary connection\r\n");
                struct sockaddr_in dataAddr{}; socklen_t dataLen = sizeof(dataAddr);
                dataSock = accept(pasvServerSock, (struct sockaddr*)&dataAddr, &dataLen);
                char* fileBuf = (char*)malloc(65536);
                if (dataSock >= 0 && fileBuf) {
                    size_t bytes;
                    while ((bytes = fread(fileBuf, 1, 65536, f)) > 0) send(dataSock, fileBuf, bytes, 0);
                }
                if (fileBuf) free(fileBuf);
                fclose(f);
                if (dataSock >= 0) { close(dataSock); dataSock = -1; }
                close(pasvServerSock); pasvServerSock = -1;
                sendResponse(clientSock, "226 Transfer complete\r\n");
            }
        } else if (strncmp(buf, "STOR", 4) == 0) {
            if (pasvServerSock < 0) { sendResponse(clientSock, "425 Use PASV first\r\n"); continue; }
            char fullPath[1200];
            if (buf[5] == '/') snprintf(fullPath, sizeof(fullPath), "%s", buf + 5);
            else snprintf(fullPath, sizeof(fullPath), "%s/%s", strcmp(cwd, "/") == 0 ? "" : cwd, buf + 5);
            FILE* f = fopen(fullPath, "wb");
            if (!f) { close(pasvServerSock); pasvServerSock = -1; sendResponse(clientSock, "550 Cannot create file\r\n"); }
            else {
                sendResponse(clientSock, "150 Ready to receive\r\n");
                struct sockaddr_in dataAddr{}; socklen_t dataLen = sizeof(dataAddr);
                dataSock = accept(pasvServerSock, (struct sockaddr*)&dataAddr, &dataLen);
                char* fileBuf = (char*)malloc(65536);
                if (dataSock >= 0 && fileBuf) {
                    int bytes;
                    while ((bytes = recv(dataSock, fileBuf, 65536, 0)) > 0) fwrite(fileBuf, 1, bytes, f);
                }
                if (fileBuf) free(fileBuf);
                fclose(f);
                if (dataSock >= 0) { close(dataSock); dataSock = -1; }
                close(pasvServerSock); pasvServerSock = -1;
                sendResponse(clientSock, "226 Transfer complete\r\n");
            }
        } else if (strncmp(buf, "QUIT", 4) == 0) { sendResponse(clientSock, "221 Goodbye\r\n"); break; }
        else sendResponse(clientSock, "502 Command not implemented\r\n");
    }
    if (buf) free(buf);
    if (pasvServerSock >= 0) close(pasvServerSock);

    close(clientSock);
    return nullptr;
}

void* ftpServerThread(void* arg) {
    jbc_cred cred; jbc_get_cred(&cred); jbc_jailbreak_cred(&cred); jbc_set_cred(&cred);
    int serverSock = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1; setsockopt(serverSock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET; serverAddr.sin_addr.s_addr = INADDR_ANY; serverAddr.sin_port = htons(FTP_PORT);
    if (bind(serverSock, (struct sockaddr*)&serverAddr, sizeof(serverAddr)) < 0) {
        ftpRunning = false;
        snprintf(statusMessage, sizeof(statusMessage), "FTP Error: Port 2121 already in use.");
        return nullptr;
    }
    listen(serverSock, 5);
    snprintf(statusMessage, sizeof(statusMessage), "FTP Server running on port 2121.");
    while (ftpRunning) {
        struct sockaddr_in clientAddr{}; socklen_t clientLen = sizeof(clientAddr);
        int clientSock = accept(serverSock, (struct sockaddr*)&clientAddr, &clientLen);
        if (clientSock >= 0) {
            int* sockPtr = (int*)malloc(sizeof(int)); *sockPtr = clientSock;
            pthread_t clientTid; pthread_attr_t pattr; pthread_attr_init(&pattr); pthread_attr_setstacksize(&pattr, 1024 * 1024);
            pthread_create(&clientTid, &pattr, ftpClientHandler, sockPtr); pthread_attr_destroy(&pattr); pthread_detach(clientTid);
        }
    }
    close(serverSock);
    return nullptr;
}
void copyDirectoryWithProgress(const char* src, const char* dst) {
    mkdir(dst, 0777);
    DIR* dir = opendir(src);
    if (!dir) return;
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char srcPath[1024], dstPath[1024];
        snprintf(srcPath, sizeof(srcPath), "%s/%s", src, entry->d_name);
        snprintf(dstPath, sizeof(dstPath), "%s/%s", dst, entry->d_name);
        struct stat st{};
        if (stat(srcPath, &st) == 0 && S_ISDIR(st.st_mode)) copyDirectoryWithProgress(srcPath, dstPath);
        else {
            FILE* in = fopen(srcPath, "rb"); FILE* out = fopen(dstPath, "wb");
            if (in && out) {
                char* buf = (char*)malloc(65536);
                if (buf) {
                    size_t n;
                    while ((n = fread(buf, 1, 65536, in)) > 0) {
                        fwrite(buf, 1, n, out);
                        transferDoneBytes += n;
                        if (transferTotalBytes > 0) {
                            transferProgress = (float)transferDoneBytes / (float)transferTotalBytes;
                            if (transferProgress > 1.0f) transferProgress = 1.0f;
                        }
                    }
                    free(buf);
                }
            }
            if (in) fclose(in); if (out) fclose(out);
        }
    }
    closedir(dir);
}


std::vector<SaveEntry> scanUsbSaves(const std::string& usbMount, uint64_t& outTotalBytes) {
    std::vector<SaveEntry> list;
    outTotalBytes = 0;
    char usbSaveDir[512];
    snprintf(usbSaveDir, sizeof(usbSaveDir), "%s/PS4/SAVES", usbMount.c_str());
    DIR* dir = opendir(usbSaveDir);
    if (!dir) return list;

    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.' || strncmp(entry->d_name, "sce_", 4) == 0) continue;
        char gamePath[1024], sfoPath[1024];
        snprintf(gamePath, sizeof(gamePath), "%s/%s", usbSaveDir, entry->d_name);
        struct stat st{};
        if (stat(gamePath, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        snprintf(sfoPath, sizeof(sfoPath), "%s/sce_sys/param.sfo", gamePath);
        SaveEntry se;
        se.titleId = entry->d_name;
        se.gameName = parseParamSfoTitle(sfoPath, se.titleId);
        se.sizeBytes = getDirSizeRecursive(gamePath);
        outTotalBytes += se.sizeBytes;

        char tbuf[64] = "USB Backup";
        struct tm* tmInfo = localtime(&st.st_mtime);
        if (tmInfo) strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M", tmInfo);
        se.dateStr = tbuf;
        loadGameIconAndTitle(gamePath, se);
        list.push_back(se);
    }
    closedir(dir);
    return list;
}

void* transferWorkerThread(void* arg) {
    jbc_cred cred; jbc_get_cred(&cred); jbc_jailbreak_cred(&cred); jbc_set_cred(&cred);
    TransferJob* job = (TransferJob*)arg;
    transferDoneBytes = 0;
    transferProgress = 0.0f;

    if (!job->isRestore) {
        size_t pos = job->dstPath.find("/PS4/SAVES");
        if (pos != std::string::npos) {
            mkdir(job->dstPath.substr(0, pos + 4).c_str(), 0777);
            mkdir(job->dstPath.substr(0, pos + 10).c_str(), 0777);
        }
    }

    copyDirectoryWithProgress(job->srcPath.c_str(), job->dstPath.c_str());
    transferProgress = 1.0f;
    if (!job->isRestore) {
        backupCompleteBadge = true;
        snprintf(statusMessage, sizeof(statusMessage), "Backup complete! %s saved to %s.", job->label.c_str(), job->usbName.c_str());
    } else {
        snprintf(statusMessage, sizeof(statusMessage), "Restore complete! %s restored from %s.", job->label.c_str(), job->usbName.c_str());
    }
    transferActive = false;
    delete job;
    return nullptr;
}


struct FileItem {
    std::string name;
    bool isDir;
    uint64_t sizeBytes;
};

bool fileExplorerMode = false;
std::string fmCurrentPath = "/";
std::string fmClipboardPath = "";
std::string fmClipboardName = "";
bool fmClipboardIsDir = false;
std::vector<FileItem> fmItems;
int fmCursor = 0;

bool saveConfirmDelete = false;
std::string saveDeleteTargetPath = "";
std::string saveDeleteMetaPath = "";
std::string saveDeleteTargetName = "";
bool fmConfirmDelete = false;
std::string fmDeleteTargetPath = "";
std::string fmDeleteTargetName = "";
bool fmDeleteTargetIsDir = false;

void deleteRecursive(const char* path) {
    struct stat st{};
    if (stat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR* d = opendir(path);
        if (d) {
            struct dirent* ent;
            while ((ent = readdir(d)) != NULL) {
                if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
                std::string child = std::string(path) + "/" + ent->d_name;
                deleteRecursive(child.c_str());
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

void fmRefreshDir() {
    fmItems.clear();
    if (fmCurrentPath != "/") fmItems.push_back({"..", true, 0});
    DIR* d = opendir(fmCurrentPath.c_str());
    if (!d) return;
    std::vector<FileItem> dirs, files;
    struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        std::string full = (fmCurrentPath == "/") ? ("/" + std::string(ent->d_name)) : (fmCurrentPath + "/" + ent->d_name);
        struct stat st{};
        bool isD = false; uint64_t sz = 0;
        if (stat(full.c_str(), &st) == 0) {
            isD = S_ISDIR(st.st_mode);
            sz = isD ? 0 : (uint64_t)st.st_size;
        }
        if (isD) dirs.push_back({ent->d_name, true, 0});
        else files.push_back({ent->d_name, false, sz});
    }
    closedir(d);
    for (auto& x : dirs) fmItems.push_back(x);
    for (auto& x : files) fmItems.push_back(x);
    if (fmCursor >= (int)fmItems.size()) fmCursor = fmItems.empty() ? 0 : (int)fmItems.size() - 1;
}

void copySingleFile(const char* src, const char* dst) {
    FILE* in = fopen(src, "rb"); FILE* out = fopen(dst, "wb");
    if (in && out) {
        char* buf = (char*)malloc(65536);
        if (buf) {
            size_t n;
            while ((n = fread(buf, 1, 65536, in)) > 0) {
                fwrite(buf, 1, n, out);
                transferDoneBytes += n;
                if (transferTotalBytes > 0) {
                    transferProgress = (float)transferDoneBytes / (float)transferTotalBytes;
                    if (transferProgress > 1.0f) transferProgress = 1.0f;
                }
            }
            free(buf);
        }
    }
    if (in) fclose(in); if (out) fclose(out);
}

void* fmPasteWorker(void* arg) {
    jbc_cred cred; jbc_get_cred(&cred); jbc_jailbreak_cred(&cred); jbc_set_cred(&cred);
    TransferJob* job = (TransferJob*)arg;
    transferDoneBytes = 0; transferProgress = 0.0f;
    if (job->isAll) copyDirectoryWithProgress(job->srcPath.c_str(), job->dstPath.c_str());
    else copySingleFile(job->srcPath.c_str(), job->dstPath.c_str());
    transferProgress = 1.0f;
    snprintf(statusMessage, sizeof(statusMessage), "Pasted %s successfully!", job->label.c_str());
    transferActive = false;
    delete job;
    return nullptr;
}

int main() {
    
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_NET);
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_PAD);

    scene = new Scene2D(SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_DEPTH);
    if (!scene->Init(0xC000000, 2)) return -1;

    scene->InitFont(&fontTitle, "/app0/font.ttf", 32);
    scene->InitFont(&fontMed,   "/app0/font.ttf", 25);
    scene->InitFont(&fontSmall, "/app0/font.ttf", 20);
    scene->InitFont(&fontTiny,  "/app0/font.ttf", 18);
    jbc_cred cred; jbc_get_cred(&cred); jbc_jailbreak_cred(&cred); jbc_set_cred(&cred);

    sceUserServiceInitialize(nullptr);
    OrbisUserServiceUserId userId; sceUserServiceGetInitialUser(&userId);
    scePadInit(); int padHandle = scePadOpen(userId, 0, 0, nullptr);

    char ps4Ip[64] = "Checking...";
    getPS4IpAddress(ps4Ip, sizeof(ps4Ip));

    std::string usbMount = "/mnt/usb0", usbLabel = "USB0";
    double usbFreeGB = 0.0;
    bool usbConnected = detectUsbMount(usbMount, usbLabel, usbFreeGB);

    std::string saveBasePath;
    uint64_t totalInternalBytes = 0, totalUsbBytes = 0;
    std::vector<SaveEntry> internalSaves = scanSaveEntries(saveBasePath, totalInternalBytes);
    std::vector<SaveEntry> usbSaves = scanUsbSaves(usbMount, totalUsbBytes);
    int rightViewMode = 0; // 0 = INTERNAL SAVES, 1 = USB SAVES

    int selectedSaveIdx = 0, cursorSaveIdx = 0, selectedOption = 0, activePane = 0, frameID = 0;
    const int numOptions = 5;
    uint32_t prevButtons = 0;
    int upHoldFrames = 0, downHoldFrames = 0;

    Color colBg = {0,0,0}, colHeader = {10,12,16}, colPanel = {8,10,14}, colCard = {16,18,24};
    Color colCardGlow = {14,42,68}, colBorderDim = {38,52,70}, colCyan = {34,211,238};
    Color colCyanBright = {103,232,249}, colGreenPill = {74,222,128}, colRed = {248,113,113};
    Color colWhite = {241,245,249}, colGray = {148,163,184}, colDarkText = {8,20,36};

    while (true) {
        if (frameID % 60 == 0) usbConnected = detectUsbMount(usbMount, usbLabel, usbFreeGB);
        std::vector<SaveEntry>& saves = (rightViewMode == 0) ? internalSaves : usbSaves;
        uint64_t totalSavesBytes = (rightViewMode == 0) ? totalInternalBytes : totalUsbBytes;
        OrbisPadData padData{};
        scePadReadState(padHandle, &padData);
        uint32_t pressed = padData.buttons & ~prevButtons;
        prevButtons = padData.buttons;

        if (padData.buttons & ORBIS_PAD_BUTTON_UP) upHoldFrames++; else upHoldFrames = 0;
        if (padData.buttons & ORBIS_PAD_BUTTON_DOWN) downHoldFrames++; else downHoldFrames = 0;
        bool stepUp   = (pressed & ORBIS_PAD_BUTTON_UP)   || (upHoldFrames > 18 && (upHoldFrames % 3 == 0));
        bool stepDown = (pressed & ORBIS_PAD_BUTTON_DOWN) || (downHoldFrames > 18 && (downHoldFrames % 3 == 0));

        if (!fmConfirmDelete && (pressed & (ORBIS_PAD_BUTTON_OPTIONS | 0x00000008 | ORBIS_PAD_BUTTON_L2))) {
            fileExplorerMode = !fileExplorerMode;
            if (fileExplorerMode) {
                fmRefreshDir();
                snprintf(statusMessage, sizeof(statusMessage), "File Explorer: [X] Open  [O] Back  [SQ] Copy  [TRI] Paste  [OPTIONS] Exit");
            } else {
                snprintf(statusMessage, sizeof(statusMessage), "Returned to Save & FTP Manager.");
            }
        }

        if (fileExplorerMode) {
            if (fmConfirmDelete) {
                if (pressed & (ORBIS_PAD_BUTTON_CROSS | 0x4000)) {
                    deleteRecursive(fmDeleteTargetPath.c_str());
                    snprintf(statusMessage, sizeof(statusMessage), "Deleted: %s", fmDeleteTargetName.c_str());
                    fmConfirmDelete = false;
                    fmRefreshDir();
                } else if (!fmConfirmDelete && (pressed & (ORBIS_PAD_BUTTON_CIRCLE | 0x00002000))) {
                    fmConfirmDelete = false;
                    snprintf(statusMessage, sizeof(statusMessage), "Delete cancelled.");
                }
            } else if (!fmItems.empty()) {
                if (pressed & (ORBIS_PAD_BUTTON_R2 | 0x00000200)) {
                    FileItem& it = fmItems[fmCursor];
                    if (it.name != "..") {
                        fmConfirmDelete = true;
                        fmDeleteTargetName = it.name;
                        fmDeleteTargetIsDir = it.isDir;
                        fmDeleteTargetPath = (fmCurrentPath == "/") ? ("/" + it.name) : (fmCurrentPath + "/" + it.name);
                    }
                }
                if (stepUp)   fmCursor = (fmCursor - 1 + (int)fmItems.size()) % (int)fmItems.size();
                if (stepDown) fmCursor = (fmCursor + 1) % (int)fmItems.size();
                if (pressed & (ORBIS_PAD_BUTTON_CROSS | 0x4000)) {
                    FileItem& it = fmItems[fmCursor];
                    if (it.name == "..") {
                        size_t sl = fmCurrentPath.find_last_of('/');
                        fmCurrentPath = (sl == 0 || sl == std::string::npos) ? "/" : fmCurrentPath.substr(0, sl);
                        fmCursor = 0; fmRefreshDir();
                    } else if (it.isDir) {
                        fmCurrentPath = (fmCurrentPath == "/") ? ("/" + it.name) : (fmCurrentPath + "/" + it.name);
                        fmCursor = 0; fmRefreshDir();
                    }
                }
                if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
                    FileItem& it = fmItems[fmCursor];
                    if (it.name != "..") {
                        fmClipboardName = it.name; fmClipboardIsDir = it.isDir;
                        fmClipboardPath = (fmCurrentPath == "/") ? ("/" + it.name) : (fmCurrentPath + "/" + it.name);
                        snprintf(statusMessage, sizeof(statusMessage), "Copied to clipboard: %s", fmClipboardPath.c_str());
                    }
                }
            }
            if (!fmConfirmDelete && (pressed & (ORBIS_PAD_BUTTON_CIRCLE | 0x00002000))) {
                if (fmCurrentPath != "/") {
                    size_t sl = fmCurrentPath.find_last_of('/');
                    fmCurrentPath = (sl == 0 || sl == std::string::npos) ? "/" : fmCurrentPath.substr(0, sl);
                    fmCursor = 0; fmRefreshDir();
                } else {
                    fileExplorerMode = false;
                    snprintf(statusMessage, sizeof(statusMessage), "Returned to Save & FTP Manager.");
                }
            }
            if (!fmConfirmDelete && (pressed & ORBIS_PAD_BUTTON_TRIANGLE)) {
                if (fmClipboardPath.empty()) snprintf(statusMessage, sizeof(statusMessage), "Clipboard empty! Press Square on a file/folder first.");
                else if (!transferActive) {
                    TransferJob* job = new TransferJob();
                    job->isAll = fmClipboardIsDir; job->label = fmClipboardName; job->srcPath = fmClipboardPath;
                    job->dstPath = (fmCurrentPath == "/") ? ("/" + fmClipboardName) : (fmCurrentPath + "/" + fmClipboardName);
                    struct stat st{};
                    transferTotalBytes = fmClipboardIsDir ? getDirSizeRecursive(job->srcPath.c_str()) : (stat(job->srcPath.c_str(), &st) == 0 ? st.st_size : 1);
                    transferActive = true;
                    snprintf(statusMessage, sizeof(statusMessage), "Pasting %s in background...", fmClipboardName.c_str());
                    pthread_t tid; pthread_attr_t pattr; pthread_attr_init(&pattr); pthread_attr_setstacksize(&pattr, 2 * 1024 * 1024);
                    pthread_create(&tid, &pattr, fmPasteWorker, job); pthread_attr_destroy(&pattr); pthread_detach(tid);
                }
            }

            scene->DrawRectangle(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, colBg);
            scene->DrawRectangle(0, 0, SCREEN_WIDTH, 74, colHeader);
            scene->DrawRectangle(0, 74, SCREEN_WIDTH, 2, colBorderDim);
            drawRoundRect(55, 16, 42, 42, 10, colCyan);
            drawTextTTF(fontTiny, 64, 30, "DIR", colDarkText, colCyan);
            drawTextTTF(fontTitle, 112, 24, "SORBILITY PS4 FILE EXPLORER", colCyanBright, colHeader);
            drawTextTTF(fontTiny, 1450, 32, "PRESS [OPTIONS] FOR DASHBOARD", colGray, colHeader);

            drawRoundCard(55, 86, 1685, 42, 10, 1, colCard, colBorderDim);
            drawTextTTF(fontTiny, 75, 100, "EXPLORER:  [UP/DN] Scroll  |  [X] Open  |  [O] Back/Exit  |  [SQ] Copy  |  [TRI] Paste  |  [R2] Delete  |  [L2/OPT] Exit", colCyanBright, colCard);

            drawRoundCard(55, 140, 1730, 44, 10, 2, colCard, colCyan);
            char pathHdr[512];
            snprintf(pathHdr, sizeof(pathHdr), "CURRENT PATH:  %s     |     CLIPBOARD:  %s", fmCurrentPath.c_str(), fmClipboardPath.empty() ? "None" : fmClipboardName.c_str());
            drawTextTTF(fontTiny, 75, 155, pathHdr, colWhite, colCard);

            drawRoundCard(55, 198, 1730, 765, 16, 2, colPanel, colBorderDim);
            int maxRows = 13;
            int startRow = (fmCursor >= maxRows) ? (fmCursor - maxRows + 1) : 0;
            for (int r = 0; r < maxRows && (startRow + r) < (int)fmItems.size(); r++) {
                int idx = startRow + r;
                FileItem& it = fmItems[idx];
                int ry = 214 + r * 56;
                bool sel = (idx == fmCursor);
                if (sel) drawRoundCard(72, ry - 4, 1695, 48, 10, 2, colCardGlow, colCyanBright);
                drawRoundRect(88, ry + 4, 68, 32, 8, it.isDir ? colCyan : colCard);
                drawTextTTF(fontTiny, 102, ry + 13, it.isDir ? "DIR" : "FILE", it.isDir ? colDarkText : colCyanBright, it.isDir ? colCyan : colCard);
                char rowTxt[256]; snprintf(rowTxt, sizeof(rowTxt), "%.75s", it.name.c_str());
                drawTextTTF(fontTiny, 178, ry + 13, rowTxt, sel ? colCyanBright : colWhite, sel ? colCardGlow : colPanel);
                if (!it.isDir) {
                    char szBuf[48];
                    if (it.sizeBytes >= 1024 * 1024) snprintf(szBuf, sizeof(szBuf), "%.1f MB", (double)it.sizeBytes / (1024.0 * 1024.0));
                    else if (it.sizeBytes >= 1024) snprintf(szBuf, sizeof(szBuf), "%llu KB", (unsigned long long)(it.sizeBytes / 1024));
                    else snprintf(szBuf, sizeof(szBuf), "%llu B", (unsigned long long)it.sizeBytes);
                    drawTextTTF(fontTiny, 1580, ry + 13, szBuf, colGray, sel ? colCardGlow : colPanel);
                }
            }

            if (fmConfirmDelete) {
                drawRoundCard(460, 380, 960, 260, 20, 4, colHeader, colRed);
                drawTextTTF(fontMed, 510, 415, "CONFIRM DELETE", colRed, colHeader);
                char delMsg[256];
                snprintf(delMsg, sizeof(delMsg), "Permanently delete %s: %.42s ?", fmDeleteTargetIsDir ? "folder" : "file", fmDeleteTargetName.c_str());
                drawTextTTF(fontTiny, 510, 480, delMsg, colWhite, colHeader);
                drawRoundRect(510, 545, 340, 50, 12, colRed);
                drawTextTTF(fontTiny, 545, 562, "[X] YES, DELETE PERMANENTLY", colDarkText, colRed);
                drawRoundRect(890, 545, 260, 50, 12, colCardGlow);
                drawTextTTF(fontTiny, 945, 562, "[O] CANCEL", colWhite, colCardGlow);
            }

            scene->DrawRectangle(0, 982, SCREEN_WIDTH, 98, colHeader);
            scene->DrawRectangle(0, 982, SCREEN_WIDTH, 2, colBorderDim);
            drawCircle(68, 1018, 9, colGreenPill);
            char stLine[200]; snprintf(stLine, sizeof(stLine), "STATUS: %.85s", statusMessage);
            drawTextTTF(fontTiny, 88, 1011, stLine, colWhite, colHeader);

            scene->SubmitFlip(frameID); scene->FrameWait(frameID); scene->FrameBufferSwap(); frameID++;
            continue;
        }

        int totalTargets = (int)saves.size() + 1;
        if (saveConfirmDelete) {
            if (pressed & (ORBIS_PAD_BUTTON_CROSS | 0x4000)) {
                deleteRecursive(saveDeleteTargetPath.c_str());
                if (!saveDeleteMetaPath.empty()) deleteRecursive(saveDeleteMetaPath.c_str());
                snprintf(statusMessage, sizeof(statusMessage), "Deleted save: %s", saveDeleteTargetName.c_str());
                saveConfirmDelete = false;
                internalSaves = scanSaveEntries(saveBasePath, totalInternalBytes);
                usbSaves = scanUsbSaves(usbMount, totalUsbBytes);
                selectedSaveIdx = 0; cursorSaveIdx = 0;
            } else if (pressed & (ORBIS_PAD_BUTTON_CIRCLE | 0x00002000)) {
                saveConfirmDelete = false;
                snprintf(statusMessage, sizeof(statusMessage), "Save deletion cancelled.");
            }
            stepUp = false; stepDown = false; pressed = 0;
        } else if (activePane == 1 && cursorSaveIdx > 0 && (pressed & (ORBIS_PAD_BUTTON_R2 | 0x00000200))) {
            SaveEntry& se = saves[cursorSaveIdx - 1];
            saveConfirmDelete = true;
            saveDeleteTargetName = se.gameName + " (" + se.titleId + ")";
            if (rightViewMode == 0) {
                saveDeleteTargetPath = saveBasePath + "/" + se.titleId;
                size_t p = saveBasePath.find("/savedata");
                saveDeleteMetaPath = (p != std::string::npos) ? (saveBasePath.substr(0, p) + "/savedata_meta/" + se.titleId) : "";
            } else {
                saveDeleteTargetPath = usbMount + "/PS4/SAVES/" + se.titleId;
                saveDeleteMetaPath = "";
            }
            pressed = 0;
        }
        if (pressed & ORBIS_PAD_BUTTON_LEFT)  activePane = 0;
        if (pressed & ORBIS_PAD_BUTTON_RIGHT) { activePane = 1; cursorSaveIdx = selectedSaveIdx; }
        if (pressed & (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_TRIANGLE)) {
            rightViewMode = 1 - rightViewMode;
            selectedSaveIdx = 0; cursorSaveIdx = 0;
            if (rightViewMode == 1) usbSaves = scanUsbSaves(usbMount, totalUsbBytes);
            snprintf(statusMessage, sizeof(statusMessage), "Viewing %s list.", rightViewMode == 0 ? "INTERNAL PS4 SAVES" : "USB BACKUP SAVES");
        }

        if (stepUp) {
            if (activePane == 0) selectedOption = (selectedOption - 1 + numOptions) % numOptions;
            else cursorSaveIdx = (cursorSaveIdx - 1 + totalTargets) % totalTargets;
        }
        if (stepDown) {
            if (activePane == 0) selectedOption = (selectedOption + 1) % numOptions;
            else cursorSaveIdx = (cursorSaveIdx + 1) % totalTargets;
        }

        if (pressed & (ORBIS_PAD_BUTTON_CROSS | 0x4000)) {
            if (activePane == 1) {
                selectedSaveIdx = cursorSaveIdx;
                activePane = 0;
                const char* picked = (selectedSaveIdx == 0) ? "ALL SAVES" : saves[selectedSaveIdx - 1].gameName.c_str();
                snprintf(statusMessage, sizeof(statusMessage), "Selected target: %s. Choose Backup or Restore and press X.", picked);
            } else
            if (selectedOption == 0) {
                if (!ftpRunning) {
                    ftpRunning = true; pthread_t ftpTid; pthread_attr_t fpattr; pthread_attr_init(&fpattr); pthread_attr_setstacksize(&fpattr, 1024 * 1024); pthread_create(&ftpTid, &fpattr, ftpServerThread, nullptr); pthread_attr_destroy(&fpattr); pthread_detach(ftpTid);
                } else {
                    ftpRunning = false; snprintf(statusMessage, sizeof(statusMessage), "FTP Server stopped.");
                }
            } else if (selectedOption == 1) {
                if (transferActive) {
                    snprintf(statusMessage, sizeof(statusMessage), "Transfer already in progress, please wait...");
                } else {
                    usbConnected = detectUsbMount(usbMount, usbLabel, usbFreeGB);
                    if (!usbConnected) snprintf(statusMessage, sizeof(statusMessage), "Error: No USB drive detected at /mnt/usb0 or /mnt/usb1!");
                    else if (rightViewMode != 0) snprintf(statusMessage, sizeof(statusMessage), "Switch to INTERNAL SAVES (press L1/R1) to back up to USB.");
                    else {
                        TransferJob* job = new TransferJob();
                        job->isRestore = false; job->usbName = usbLabel;
                        if (selectedSaveIdx == 0) {
                            job->isAll = true; job->label = "ALL SAVES";
                            job->srcPath = saveBasePath;
                            job->dstPath = usbMount + "/PS4/SAVES";
                            transferTotalBytes = totalInternalBytes;
                        } else {
                            SaveEntry& se = internalSaves[selectedSaveIdx - 1];
                            job->isAll = false; job->label = se.gameName;
                            job->srcPath = saveBasePath + "/" + se.titleId;
                            job->dstPath = usbMount + "/PS4/SAVES/" + se.titleId;
                            transferTotalBytes = se.sizeBytes;
                        }
                        transferActive = true; backupCompleteBadge = false;
                        snprintf(statusMessage, sizeof(statusMessage), "Backing up %s to %s in background...", job->label.c_str(), usbLabel.c_str());
                        pthread_t tid; pthread_attr_t pattr; pthread_attr_init(&pattr); pthread_attr_setstacksize(&pattr, 2 * 1024 * 1024); pthread_create(&tid, &pattr, transferWorkerThread, job); pthread_attr_destroy(&pattr); pthread_detach(tid);
                    }
                }
            } else if (selectedOption == 2) {
                if (transferActive) {
                    snprintf(statusMessage, sizeof(statusMessage), "Transfer already in progress, please wait...");
                } else {
                    usbConnected = detectUsbMount(usbMount, usbLabel, usbFreeGB);
                    if (!usbConnected) snprintf(statusMessage, sizeof(statusMessage), "Error: No USB drive detected!");
                    else {
                        TransferJob* job = new TransferJob();
                        job->isRestore = true; job->usbName = usbLabel;
                        std::string srcRoot = usbMount + "/PS4/SAVES";
                        if (selectedSaveIdx == 0) {
                            job->isAll = true; job->label = "ALL SAVES";
                            job->srcPath = srcRoot;
                            job->dstPath = saveBasePath;
                            transferTotalBytes = getDirSizeRecursive(srcRoot.c_str());
                        } else {
                            SaveEntry& se = saves[selectedSaveIdx - 1];
                            job->isAll = false; job->label = se.gameName;
                            job->srcPath = srcRoot + "/" + se.titleId;
                            job->dstPath = saveBasePath + "/" + se.titleId;
                            transferTotalBytes = getDirSizeRecursive(job->srcPath.c_str());
                        }
                        transferActive = true;
                        snprintf(statusMessage, sizeof(statusMessage), "Restoring %s from %s in background...", job->label.c_str(), usbLabel.c_str());
                        pthread_t tid; pthread_attr_t pattr; pthread_attr_init(&pattr); pthread_attr_setstacksize(&pattr, 2 * 1024 * 1024); pthread_create(&tid, &pattr, transferWorkerThread, job); pthread_attr_destroy(&pattr); pthread_detach(tid);
                    }
                }
            } else if (selectedOption == 3) {
                internalSaves = scanSaveEntries(saveBasePath, totalInternalBytes); usbSaves = scanUsbSaves(usbMount, totalUsbBytes); selectedSaveIdx = 0; cursorSaveIdx = 0;
                getPS4IpAddress(ps4Ip, sizeof(ps4Ip)); usbConnected = detectUsbMount(usbMount, usbLabel, usbFreeGB);
                snprintf(statusMessage, sizeof(statusMessage), "Refreshed: %zu game saves found, %s %s.", saves.size(), usbLabel.c_str(), usbConnected ? "connected" : "not detected");
            } else if (selectedOption == 4) {
                fileExplorerMode = true; fmRefreshDir();
                snprintf(statusMessage, sizeof(statusMessage), "Opened PS4 File Explorer. Press OPTIONS anytime to return.");
            }
        }

        // --- CLEAN NON-OVERLAPPING RENDERER ---
        scene->DrawRectangle(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, colBg);

        // 1. Top Header Bar (TV Safe-Zone: x=50..1830)
        scene->DrawRectangle(0, 0, SCREEN_WIDTH, 74, colHeader);
        scene->DrawRectangle(0, 74, SCREEN_WIDTH, 2, colBorderDim);
        drawRoundRect(55, 16, 42, 42, 10, colCyan);
        drawTextTTF(fontTiny, 64, 30, "FTP", colDarkText, colCyan);
        drawTextTTF(fontTitle, 112, 24, "SORBILITY SAVE & FTP MANAGER", colCyanBright, colHeader);
        drawTextTTF(fontTiny, 1440, 28, "HOMEBREW v1.2 | PS4", colGray, colHeader);

        // 2. Clear Controller Button Guide Bar
        drawRoundCard(55, 86, 1685, 42, 10, 1, colCard, colBorderDim);
        drawTextTTF(fontTiny, 75, 100, "CONTROLS:  [L/R] Switch Panel   |   [UP/DN] Scroll   |   [X] Confirm   |   [L1 / R1] Toggle Internal / USB Saves", colCyanBright, colCard);

        // 3. Target Save Selector Pill
        drawTextTTF(fontTiny, 60, 152, "SELECTED TARGET:", colCyanBright, colBg);
        drawRoundCard(240, 140, 490, 40, 20, 2, colCard, colCyan);
        const char* targetName = (selectedSaveIdx == 0) ? "ALL SAVES" : saves[selectedSaveIdx - 1].gameName.c_str();
        char targetDisplay[128];
        snprintf(targetDisplay, sizeof(targetDisplay), "<<  %.28s  >>", targetName);
        drawTextTTF(fontTiny, 265, 153, targetDisplay, colWhite, colCard);

        char countLabel[48];
        snprintf(countLabel, sizeof(countLabel), "(%d of %d)", selectedSaveIdx + 1, totalTargets);
        drawTextTTF(fontTiny, 748, 153, countLabel, colGray, colBg);

        // 4. Left Column: 4 Action Cards (x=55, w=835)
        char pathLine[128];
        snprintf(pathLine, sizeof(pathLine), "Path: %s/PS4/SAVES/", usbMount.c_str());

        for (int i = 0; i < numOptions; i++) {
            int cardY = 196 + i * 154;
            bool active = (i == selectedOption);
            Color cFill = active ? colCardGlow : colCard;
            drawRoundCard(55, cardY, 835, 140, 18, active ? 4 : 2, cFill, active ? colCyanBright : colBorderDim);

            drawCircle(118, cardY + 70, 32, active ? colCyan : colCardGlow);
            const char* iconGlyph[4] = { "FTP", "USB", "RST", "REF" };
            drawTextTTF(fontTiny, 104, cardY + 63, iconGlyph[i], active ? colDarkText : colCyanBright, active ? colCyan : colCardGlow);

            if (i == 0) {
                drawTextTTF(fontMed, 175, cardY + 30, "1. FTP Server (Port 2121)", colWhite, cFill);
                char sub0[128];
                snprintf(sub0, sizeof(sub0), "Status: %s  |  Connect via FileZilla on Port 2121", ftpRunning ? "RUNNING" : "STOPPED");
                drawTextTTF(fontTiny, 175, cardY + 82, sub0, colGray, cFill);

                Color pillCol = ftpRunning ? colGreenPill : colBorderDim;
                drawRoundRect(745, cardY + 28, 120, 34, 16, pillCol);
                drawTextTTF(fontTiny, ftpRunning ? 772 : 762, cardY + 34, ftpRunning ? "ACTIVE" : "STOPPED", colDarkText, pillCol);
            } else if (i == 1) {
                char title1[96];
                snprintf(title1, sizeof(title1), "2. Backup Save(s) to %s", usbLabel.c_str());
                drawTextTTF(fontMed, 175, cardY + 24, title1, colWhite, cFill);
                drawTextTTF(fontTiny, 175, cardY + 66, pathLine, colGray, cFill);

                if (backupCompleteBadge) {
                    drawRoundRect(745, cardY + 24, 120, 34, 16, colCyan);
                    drawTextTTF(fontTiny, 776, cardY + 30, "DONE", colDarkText, colCyan);
                }

                drawRoundRect(175, cardY + 90, 660, 10, 5, colBg);
                int barW = (int)(660.0f * transferProgress);
                if (barW > 0) drawRoundRect(175, cardY + 90, barW, 10, 5, colCyanBright);

                char progTxt[128], doneStr[32], totStr[32];
                formatSize(transferDoneBytes, doneStr, sizeof(doneStr));
                formatSize(transferTotalBytes, totStr, sizeof(totStr));
                snprintf(progTxt, sizeof(progTxt), "Progress: %d%%  (%s / %s)", (int)(transferProgress * 100), doneStr, totStr);
                drawTextTTF(fontTiny, 175, cardY + 108, progTxt, colWhite, cFill);
            } else if (i == 2) {
                char title2[96];
                snprintf(title2, sizeof(title2), "3. Restore Save(s) from %s", usbLabel.c_str());
                drawTextTTF(fontMed, 175, cardY + 30, title2, colWhite, cFill);
                drawTextTTF(fontTiny, 175, cardY + 82, pathLine, colGray, cFill);
            } else if (i == 3) {
                drawTextTTF(fontMed, 175, cardY + 24, "4. Refresh Saves & Network", colWhite, cFill);
                drawTextTTF(fontTiny, 175, cardY + 72, "Rescan connected USB drive and PS4 IP address", colGray, cFill);
            } else {
                drawTextTTF(fontMed, 175, cardY + 24, "5. PS4 File Explorer (Root / USB)", colWhite, cFill);
                drawTextTTF(fontTiny, 175, cardY + 72, "Browse, copy & paste files across PS4 and USB (or press OPTIONS)", colGray, cFill);
            }
        }

        // 5. Right Column: GAME SAVES Panel (x=915, w=915 -> ends at 1830 inside TV safe zone)
        drawRoundCard(895, 140, 845, 818, 18, (activePane == 1) ? 4 : 2, colPanel, (activePane == 1) ? colCyanBright : colBorderDim);
        char panelHdr[64];
        snprintf(panelHdr, sizeof(panelHdr), "%s (%zu)  [L1/R1: Switch | R2: Delete]", rightViewMode == 0 ? "INTERNAL SAVES" : "USB SAVES", saves.size());
        drawTextTTF(fontTiny, 915, 160, panelHdr, colCyanBright, colPanel);
        scene->DrawRectangle(910, 198, 815, 2, colBorderDim);

        // ALL SAVES Row
        char allSummary[128], totFmt[32];
        formatSize(totalSavesBytes, totFmt, sizeof(totFmt));
        int activeSaveRow = (activePane == 1) ? cursorSaveIdx : selectedSaveIdx;
        snprintf(allSummary, sizeof(allSummary), "ALL SAVES   |   %zu Games   |   Total Size: %s", saves.size(), totFmt);
        if (activeSaveRow == 0) drawRoundCard(910, 210, 815, 48, 10, 2, colCardGlow, colCyanBright);
        drawTextTTF(fontTiny, 925, 224, allSummary, colCyanBright, (activeSaveRow == 0) ? colCardGlow : colPanel);

        // Individual Save Rows (up to 4 visible)
        int startIdx = (activeSaveRow > 3) ? (activeSaveRow - 3) : 0;
        for (int row = 0; row < 4 && (startIdx + row) < (int)saves.size(); row++) {
            int idx = startIdx + row;
            SaveEntry& se = saves[idx];
            int rowY = 276 + row * 165;
            bool rowSel = (activeSaveRow == idx + 1);
            if (rowSel) drawRoundCard(910, rowY - 6, 815, 146, 12, 3, colCardGlow, colCyanBright);

            // Game Cover Art Thumbnail (or TitleID fallback)
            drawRoundCard(920, rowY + 8, 118, 116, 8, 2, colCard, colCyan);
            if (se.iconPixels) {
                for (int iy = 0; iy < se.iconH; iy++) {
                    for (int ix = 0; ix < se.iconW; ix++) {
                        uint32_t p = se.iconPixels[iy * se.iconW + ix];
                        Color c = { (uint8_t)((p >> 16) & 0xFF), (uint8_t)((p >> 8) & 0xFF), (uint8_t)(p & 0xFF) };
                        scene->DrawPixel(922 + ix, rowY + 10 + iy, c);
                    }
                }
                scene->DrawRectangle(920, rowY + 8, 118, 2, colCyan);
                scene->DrawRectangle(920, rowY + 122, 118, 2, colCyan);
                scene->DrawRectangle(920, rowY + 8, 2, 116, colCyan);
                scene->DrawRectangle(1036, rowY + 8, 2, 116, colCyan);
            } else {
                char shortId[16]; snprintf(shortId, sizeof(shortId), "%.9s", se.titleId.c_str()); drawTextTTF(fontTiny, 928, rowY + 56, shortId, colCyanBright, colCard);
            }

            // Game Name & Size/Date
            char cleanName[48];
            snprintf(cleanName, sizeof(cleanName), "%.26s", se.gameName.c_str());
            drawTextTTF(fontMed, 1050, rowY + 22, cleanName, colWhite, rowSel ? colCardGlow : colPanel);

            char meta[160], szStr[32];
            formatSize(se.sizeBytes, szStr, sizeof(szStr));
            snprintf(meta, sizeof(meta), "%.22s  |  %s  |  %s", se.titleId.c_str(), szStr, se.dateStr.c_str());
            drawTextTTF(fontTiny, 1050, rowY + 74, meta, colGray, rowSel ? colCardGlow : colPanel);

            scene->DrawRectangle(915, rowY + 148, 805, 1, colBorderDim);
        }

        if (saveConfirmDelete) {
            drawRoundCard(450, 380, 980, 260, 20, 4, colHeader, colRed);
            drawTextTTF(fontMed, 500, 415, "CONFIRM DELETE SAVE", colRed, colHeader);
            char sDelMsg[256];
            snprintf(sDelMsg, sizeof(sDelMsg), "Permanently delete %s save: %.38s ?", rightViewMode == 0 ? "INTERNAL" : "USB", saveDeleteTargetName.c_str());
            drawTextTTF(fontTiny, 500, 480, sDelMsg, colWhite, colHeader);
            drawRoundRect(500, 545, 340, 50, 12, colRed);
            drawTextTTF(fontTiny, 535, 562, "[X] YES, DELETE SAVE", colDarkText, colRed);
            drawRoundRect(880, 545, 260, 50, 12, colCardGlow);
            drawTextTTF(fontTiny, 935, 562, "[O] CANCEL", colWhite, colCardGlow);
        }

        // 6. Bottom Status Bar (Two Clean Non-Overlapping Columns)
        scene->DrawRectangle(0, 982, SCREEN_WIDTH, 98, colHeader);
        scene->DrawRectangle(0, 982, SCREEN_WIDTH, 2, colBorderDim);

        drawCircle(68, 1018, 9, colGreenPill);
        char statusLine[160];
        snprintf(statusLine, sizeof(statusLine), "STATUS: %.68s", statusMessage);
        drawTextTTF(fontTiny, 88, 1011, statusLine, colWhite, colHeader);

        char rightStatus[160];
        if (usbConnected)
            snprintf(rightStatus, sizeof(rightStatus), "PS4 IP: %s:2121   |   %s: Connected (%.1f GB Free)", ps4Ip, usbLabel.c_str(), usbFreeGB);
        else
            snprintf(rightStatus, sizeof(rightStatus), "PS4 IP: %s:2121   |   USB0: Not Detected", ps4Ip);
        drawTextTTF(fontTiny, 980, 1008, rightStatus, colCyanBright, colHeader);

        scene->SubmitFlip(frameID);
        scene->FrameWait(frameID);
        scene->FrameBufferSwap();
        frameID++;
    }
    return 0;
}
