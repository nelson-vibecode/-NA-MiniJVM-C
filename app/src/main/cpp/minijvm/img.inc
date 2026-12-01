// =====================================================================
// img.inc — PNG em C++ (decodificar/gravar), java.awt.image.BufferedImage,
// javax.imageio.ImageIO (read/write PNG) e um java.awt.Graphics2D mínimo.
// Incluído DENTRO de struct Vm (minijvm.cpp). Não compile sozinho.
//
// Modelo: BufferedImage = Obj N_DUMMY (cls java/awt/image/BufferedImage)
//   mem  = pixels ARGB (int32 little-endian, w*h*4 bytes)
//   cap  = largura, lim = altura, mode = tipo (BufferedImage.TYPE_*), big = tem alpha
// Graphics2D = Obj N_DUMMY (cls java/awt/Graphics2D), src = a imagem.
// =====================================================================

static int pngPaeth(int a, int b, int c) { int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c); return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c); }

// Decodifica PNG (todos os tipos de cor, 1-16 bits, entrelaçado Adam7, tRNS). px = ARGB.
bool pngDecode(const std::vector<uint8_t>& f, int& W, int& H, bool& alpha, int& kind, std::vector<uint32_t>& px) {
    static const uint8_t SIG[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (f.size() < 33 || memcmp(f.data(), SIG, 8) != 0) return false;
    size_t p = 8; int w = 0, h = 0, depth = 0, ct = 0, inter = 0;
    std::vector<uint8_t> idat, pal, trns;
    while (p + 12 <= f.size()) {
        uint32_t len = ((uint32_t)f[p] << 24) | (f[p + 1] << 16) | (f[p + 2] << 8) | f[p + 3];
        if ((size_t)len + 12 > f.size() - p) break;
        std::string t((const char*)&f[p + 4], 4); const uint8_t* dp = &f[p + 8];
        if (t == "IHDR" && len >= 13) {
            w = (int)(((uint32_t)dp[0] << 24) | (dp[1] << 16) | (dp[2] << 8) | dp[3]); h = (int)(((uint32_t)dp[4] << 24) | (dp[5] << 16) | (dp[6] << 8) | dp[7]);
            depth = dp[8]; ct = dp[9]; inter = dp[12];
        } else if (t == "PLTE") pal.assign(dp, dp + len);
        else if (t == "tRNS") trns.assign(dp, dp + len);
        else if (t == "IDAT") idat.insert(idat.end(), dp, dp + len);
        else if (t == "IEND") break;
        p += 12 + (size_t)len;
    }
    if (w <= 0 || h <= 0 || (int64_t)w * h > 100000000LL) return false;
    int ch = ct == 0 ? 1 : ct == 2 ? 3 : ct == 3 ? 1 : ct == 4 ? 2 : ct == 6 ? 4 : 0;
    if (!ch) return false;
    if (!(depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16)) return false;
    if ((ct == 2 || ct == 4 || ct == 6) && depth < 8) return false;
    if (ct == 3 && depth == 16) return false;
    std::vector<uint8_t> raw; if (!inflateAll(idat, raw)) return false;
    int bpp = ch * depth, bpx = std::max(1, bpp / 8);
    px.assign((size_t)w * h, 0);
    alpha = (ct == 4 || ct == 6 || !trns.empty());
    kind = ct == 6 ? 6 : ct == 4 ? 6 : ct == 3 ? 13 : ct == 2 ? (trns.empty() ? 5 : 6) : (trns.empty() ? 10 : 6);
    auto smp = [&](const std::vector<uint8_t>& r, int x, int c) -> int {
        if (depth == 8) return r[(size_t)x * ch + c];
        if (depth == 16) return (r[((size_t)x * ch + c) * 2] << 8) | r[((size_t)x * ch + c) * 2 + 1];
        int bit = x * depth; return (r[bit >> 3] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
    };
    auto s8 = [&](int v) { return depth == 16 ? (v * 255 + 32767) / 65535 : depth == 8 ? v : v * 255 / ((1 << depth) - 1); };
    // O Java trata PNG cinza (8/16 bits) como "cinza linear": getRGB aplica a curva sRGB. Imitamos para dar o mesmo resultado.
    auto grayLin = [&](int v) { double m = depth == 16 ? 65535.0 : 255.0, x = v / m, e = x <= 0.0031308 ? 12.92 * x : 1.055 * pow(x, 1.0 / 2.4) - 0.055; int r = (int)(e * 255.0 + 0.5); return r < 0 ? 0 : r > 255 ? 255 : r; };
    bool linGray = (ct == 0 || ct == 4) && depth >= 8;
    size_t off = 0;
    auto doPass = [&](int pw, int ph, int x0, int y0, int dx, int dy) -> bool {
        if (pw <= 0 || ph <= 0) return true;
        size_t stride = ((size_t)pw * bpp + 7) / 8;
        if (off + (stride + 1) * (size_t)ph > raw.size()) return false;
        std::vector<uint8_t> prev(stride, 0), cur(stride);
        for (int y = 0; y < ph; y++) {
            uint8_t ft = raw[off++]; memcpy(cur.data(), &raw[off], stride); off += stride;
            for (size_t i = 0; i < stride; i++) {
                int a = i >= (size_t)bpx ? cur[i - bpx] : 0, b = prev[i], c = i >= (size_t)bpx ? prev[i - bpx] : 0, v = cur[i];
                switch (ft) { case 0: break; case 1: v += a; break; case 2: v += b; break; case 3: v += (a + b) / 2; break; case 4: v += pngPaeth(a, b, c); break; default: return false; }
                cur[i] = (uint8_t)v;
            }
            for (int x = 0; x < pw; x++) {
                int r, g, b, a = 255;
                if (ct == 0) { int v = smp(cur, x, 0); r = g = b = linGray ? grayLin(v) : s8(v); if (trns.size() >= 2 && v == ((trns[0] << 8) | trns[1])) a = 0; }
                else if (ct == 2) { int R = smp(cur, x, 0), G = smp(cur, x, 1), Bv = smp(cur, x, 2); r = s8(R); g = s8(G); b = s8(Bv);
                    if (trns.size() >= 6 && R == ((trns[0] << 8) | trns[1]) && G == ((trns[2] << 8) | trns[3]) && Bv == ((trns[4] << 8) | trns[5])) a = 0; }
                else if (ct == 3) { size_t idx = (size_t)smp(cur, x, 0); if (idx * 3 + 2 < pal.size()) { r = pal[idx * 3]; g = pal[idx * 3 + 1]; b = pal[idx * 3 + 2]; } else r = g = b = 0; a = idx < trns.size() ? trns[idx] : 255; }
                else if (ct == 4) { r = g = b = linGray ? grayLin(smp(cur, x, 0)) : s8(smp(cur, x, 0)); a = s8(smp(cur, x, 1)); }
                else { r = s8(smp(cur, x, 0)); g = s8(smp(cur, x, 1)); b = s8(smp(cur, x, 2)); a = s8(smp(cur, x, 3)); }
                px[(size_t)(y0 + y * dy) * w + x0 + x * dx] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
            }
            prev = cur;
        }
        return true;
    };
    if (!inter) { if (!doPass(w, h, 0, 0, 1, 1)) return false; }
    else {
        static const int P[7][4] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
        for (auto& q : P) { int pw = (w - q[0] + q[2] - 1) / q[2], ph = (h - q[1] + q[3] - 1) / q[3]; if (w <= q[0]) pw = 0; if (h <= q[1]) ph = 0; if (!doPass(pw, ph, q[0], q[1], q[2], q[3])) return false; }
    }
    W = w; H = h; return true;
}

static void pngPut32(std::vector<uint8_t>& o, uint32_t v) { o.push_back(v >> 24); o.push_back(v >> 16); o.push_back(v >> 8); o.push_back(v); }
static void pngChunk(std::vector<uint8_t>& o, const char* type, const std::vector<uint8_t>& data) {
    pngPut32(o, (uint32_t)data.size()); size_t s = o.size(); o.insert(o.end(), type, type + 4); o.insert(o.end(), data.begin(), data.end());
    uLong c = crc32(0, (const Bytef*)&o[s], (uInt)(o.size() - s)); pngPut32(o, (uint32_t)c);
}
std::vector<uint8_t> pngEncode(int w, int h, bool alpha, const uint8_t* pix /* ARGB int32 LE */) {
    std::vector<uint8_t> raw; int ch = alpha ? 4 : 3; raw.reserve((size_t)(w * ch + 1) * h);
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        for (int x = 0; x < w; x++) { uint32_t v; memcpy(&v, pix + ((size_t)y * w + x) * 4, 4); raw.push_back(v >> 16); raw.push_back(v >> 8); raw.push_back(v); if (alpha) raw.push_back(v >> 24); }
    }
    uLongf cl = compressBound((uLong)raw.size()); std::vector<uint8_t> z(cl);
    compress2(z.data(), &cl, raw.data(), (uLong)raw.size(), 6); z.resize(cl);
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}, hdr;
    pngPut32(hdr, w); pngPut32(hdr, h); hdr.push_back(8); hdr.push_back(alpha ? 6 : 2); hdr.push_back(0); hdr.push_back(0); hdr.push_back(0);
    pngChunk(out, "IHDR", hdr); pngChunk(out, "IDAT", z); pngChunk(out, "IEND", {});
    return out;
}

// ---- BufferedImage
Obj* newImage(int w, int h, int type, bool alpha) {
    if (w <= 0 || h <= 0) jthrow("java/lang/IllegalArgumentException", "Width (" + std::to_string(w) + ") and height (" + std::to_string(h) + ") cannot be <= 0");
    Obj* o = newObj(load("java/awt/image/BufferedImage")); o->nk = N_DUMMY; o->cap = w; o->lim = h; o->mode = type; o->big = alpha;
    o->mem = std::make_shared<std::vector<uint8_t>>((size_t)w * h * 4, 0);
    if (!alpha) { uint8_t* p = o->mem->data(); for (size_t i = 0; i < (size_t)w * h; i++) p[i * 4 + 3] = 0xFF; }
    return o;
}
static bool isImg(Obj* o) { return o && o->nk == N_DUMMY && o->mem && o->cls && o->cls->name == "java/awt/image/BufferedImage"; }
static inline uint32_t imgGet(Obj* o, int x, int y) { uint32_t v; memcpy(&v, o->mem->data() + ((size_t)y * o->cap + x) * 4, 4); return o->big ? v : (v | 0xFF000000u); }
static inline void imgSet(Obj* o, int x, int y, uint32_t v) { if (!o->big) v |= 0xFF000000u; memcpy(o->mem->data() + ((size_t)y * o->cap + x) * 4, &v, 4); }
static inline void imgBlend(Obj* o, int x, int y, uint32_t s) {
    uint32_t sa = s >> 24; if (sa == 0) return;
    if (sa == 255) { imgSet(o, x, y, s); return; }
    uint32_t d = imgGet(o, x, y), da = d >> 24, oa = sa + da * (255 - sa) / 255; if (!oa) return;
    auto mix = [&](int sh) { uint32_t sc = (s >> sh) & 255, dc = (d >> sh) & 255; return (sc * sa * 255 + dc * da * (255 - sa)) / (oa * 255); };
    imgSet(o, x, y, (oa << 24) | (mix(16) << 16) | (mix(8) << 8) | mix(0));
}

bool imgDecodeBytes(const std::vector<uint8_t>& data, Obj*& out) {
    int w, h, kind; bool alpha; std::vector<uint32_t> px;
    if (!pngDecode(data, w, h, alpha, kind, px)) return false;
    Obj* o = newImage(w, h, kind, alpha); memcpy(o->mem->data(), px.data(), px.size() * 4); out = o; return true;
}

bool imgStatic(const std::string& cls, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    if (cls == "javax/imageio/ImageIO") {
        if (n == "read") {
            Obj* in = a[0].a; if (!in) jthrow("java/lang/IllegalArgumentException", "input == null!");
            std::vector<uint8_t> data;
            if (in->nk == N_FILE) {
                FILE* f = fopen(in->s.c_str(), "rb"); if (!f) jthrow("javax/imageio/IIOException", "Can't read input file!");
                uint8_t buf[65536]; size_t r; while ((r = fread(buf, 1, sizeof buf, f)) > 0) data.insert(data.end(), buf, buf + r); fclose(f);
            } else drainIn(in, data);
            Obj* img = nullptr; ret = VA(imgDecodeBytes(data, img) ? img : nullptr); return true;
        }
        if (n == "write") {   // (RenderedImage, String, OutputStream|File)Z
            Obj* img = a[0].a; if (!img) jthrow("java/lang/IllegalArgumentException", "im == null!");
            std::string fmt = S(a[1]); for (auto& c : fmt) c = (char)tolower((unsigned char)c);
            if (!isImg(img) || (fmt != "png")) { ret = VI(0); return true; }
            std::vector<uint8_t> png = pngEncode(img->cap, img->lim, img->big, img->mem->data());
            Obj* dst = a[2].a; if (!dst) jthrow("java/lang/IllegalArgumentException", "output == null!");
            if (dst->nk == N_FILE) { FILE* f = fopen(dst->s.c_str(), "wb"); if (!f) jthrow("java/io/IOException", "Can't create output file"); fwrite(png.data(), 1, png.size(), f); fclose(f); }
            else outBytes(dst, (const char*)png.data(), png.size());
            ret = VI(1); return true;
        }
    }
    return false;
}

bool imgInit(const std::string& cls, const std::string& d, std::vector<Value>& a, Obj* o) {
    if (cls == "java/awt/image/BufferedImage") {
        int w = a[1].i, h = a[2].i, t = a[3].i;
        Obj* tmp = newImage(w, h, t, t == 2 || t == 3 || t == 6 || t == 7);
        o->nk = N_DUMMY; o->cap = tmp->cap; o->lim = tmp->lim; o->mode = tmp->mode; o->big = tmp->big; o->mem = tmp->mem; return true;
    }
    return false;
}

bool imgMethod(Obj* o, const std::string& n, const std::string& d, std::vector<Value>& a, Value& ret) {
    if (!o->cls) return false;
    const std::string& cn = o->cls->name;
    if (cn == "java/awt/image/BufferedImage" && o->mem) {
        int W = o->cap, H = o->lim;
        auto chk = [&](int x, int y) { if (x < 0 || y < 0 || x >= W || y >= H) jthrow("java/lang/ArrayIndexOutOfBoundsException", "Coordinate out of bounds!"); };
        if (n == "getWidth") { ret = VI(W); return true; }
        if (n == "getHeight") { ret = VI(H); return true; }
        if (n == "getType") { ret = VI(o->mode); return true; }
        if (n == "flush" || n == "setAccelerationPriority") return true;
        if (n == "getRGB") {
            if (a.size() == 3) { chk(a[1].i, a[2].i); ret = VI((int32_t)imgGet(o, a[1].i, a[2].i)); return true; }
            int x0 = a[1].i, y0 = a[2].i, w = a[3].i, h = a[4].i, off = a[6].i, scan = a[7].i;
            if (x0 < 0 || y0 < 0 || w < 0 || h < 0 || x0 + w > W || y0 + h > H) jthrow("java/lang/ArrayIndexOutOfBoundsException", "Coordinate out of bounds!");
            Obj* arr = a[5].a; if (!arr) { arr = newArr('I', w * h); off = 0; scan = w; }
            if (h > 0 && w > 0 && (size_t)(off + (h - 1) * scan + w) > arr->arr.size()) jthrow("java/lang/ArrayIndexOutOfBoundsException", "");
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) arr->arr[off + y * scan + x] = VI((int32_t)imgGet(o, x0 + x, y0 + y));
            ret = VA(arr); return true;
        }
        if (n == "setRGB") {
            if (a.size() == 4) { chk(a[1].i, a[2].i); imgSet(o, a[1].i, a[2].i, (uint32_t)a[3].i); return true; }
            int x0 = a[1].i, y0 = a[2].i, w = a[3].i, h = a[4].i, off = a[6].i, scan = a[7].i; Obj* arr = a[5].a;
            if (!arr) jthrow("java/lang/NullPointerException", "");
            if (x0 < 0 || y0 < 0 || w < 0 || h < 0 || x0 + w > W || y0 + h > H) jthrow("java/lang/ArrayIndexOutOfBoundsException", "Coordinate out of bounds!");
            if (h > 0 && w > 0 && (size_t)(off + (h - 1) * scan + w) > arr->arr.size()) jthrow("java/lang/ArrayIndexOutOfBoundsException", "");
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) imgSet(o, x0 + x, y0 + y, (uint32_t)arr->arr[off + y * scan + x].i);
            return true;
        }
        if (n == "getSubimage") {
            int x0 = a[1].i, y0 = a[2].i, w = a[3].i, h = a[4].i;
            if (x0 < 0 || y0 < 0 || w <= 0 || h <= 0 || x0 + w > W || y0 + h > H) jthrow("java/awt/image/RasterFormatException", "(x + width) is outside of Raster");
            Obj* s = newImage(w, h, o->mode, o->big);
            for (int y = 0; y < h; y++) memcpy(s->mem->data() + (size_t)y * w * 4, o->mem->data() + ((size_t)(y0 + y) * W + x0) * 4, (size_t)w * 4);
            ret = VA(s); return true;
        }
        if (n == "getGraphics" || n == "createGraphics") { Obj* g = newObj(load("java/awt/Graphics2D")); g->nk = N_DUMMY; g->src = o; ret = VA(g); return true; }
    }
    if (cn == "java/awt/Graphics2D" && o->src) {
        Obj* dst = o->src;
        if (n == "dispose" || n == "setRenderingHint" || n == "setComposite" || n == "setClip") return true;
        if (n == "drawImage") {
            Obj* img = a[1].a; if (!isImg(img)) { ret = VI(0); return true; }
            int x = a[2].i, y = a[3].i, w = img->cap, h = img->lim;
            if (d.rfind("(Ljava/awt/Image;IIII", 0) == 0) { w = a[4].i; h = a[5].i; }
            else if (a.size() >= 10) {   // (img, dx1, dy1, dx2, dy2, sx1, sy1, sx2, sy2, obs)
                int dx1 = a[2].i, dy1 = a[3].i, dx2 = a[4].i, dy2 = a[5].i, sx1 = a[6].i, sy1 = a[7].i, sx2 = a[8].i, sy2 = a[9].i;
                int dw = dx2 - dx1, dh = dy2 - dy1, sw = sx2 - sx1, sh = sy2 - sy1;
                for (int j = 0; j < std::abs(dh); j++) for (int i = 0; i < std::abs(dw); i++) {
                    int px = dx1 + (dw < 0 ? -i : i), py = dy1 + (dh < 0 ? -j : j);
                    int sx = sx1 + (int)((int64_t)i * sw / dw), sy = sy1 + (int)((int64_t)j * sh / dh);
                    if (px < 0 || py < 0 || px >= dst->cap || py >= dst->lim || sx < 0 || sy < 0 || sx >= img->cap || sy >= img->lim) continue;
                    imgBlend(dst, px, py, imgGet(img, sx, sy));
                }
                ret = VI(1); return true;
            }
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                int px = x + i, py = y + j; if (px < 0 || py < 0 || px >= dst->cap || py >= dst->lim) continue;
                int sx = w == img->cap ? i : (int)((int64_t)i * img->cap / w), sy = h == img->lim ? j : (int)((int64_t)j * img->lim / h);
                imgBlend(dst, px, py, imgGet(img, sx, sy));
            }
            ret = VI(1); return true;
        }
    }
    return false;
}
