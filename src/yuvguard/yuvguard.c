/* yuvguard: make D3DMetal refuse planar YUV textures (NV12, P010, ...) with E_INVALIDARG.
 *
 * D3DMetal has no Metal pixel format for them: it builds an MTLTextureDescriptor with
 * MTLPixelFormatInvalid and Metal aborts the process ("invalid pixelFormat (0)"). Steam's overlay
 * capture asks for an NV12 texture when Remote Play starts and falls back to CPU colour conversion
 * when the creation fails, so a clean failure is all it needs.
 *
 * Loaded with DYLD_INSERT_LIBRARIES (x86_64, Rosetta). When D3DMetal.framework is added it swaps
 * the resource creation slots of D3D12Device's vtable (__ZTV11D3D12Device) for wrappers. The
 * wrappers are called from Windows code, so they use the ms_abi and touch no TLS or libc. */
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <mach/mach.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>

#ifdef __x86_64__
#define MSABI __attribute__((ms_abi))
typedef long HRESULT;
#define E_INVALIDARG ((HRESULT)0x80070057L)

/* D3D12_RESOURCE_DESC / D3D12_RESOURCE_DESC1: Format (DXGI_FORMAT) at offset 32. */
static int is_planar_yuv(const void *desc)
{
    unsigned f;
    if (!desc) return 0;
    f = *(const unsigned *)((const char *)desc + 32);
    switch (f)
    {
    case 103: /* NV12 */ case 104: /* P010 */ case 105: /* P016 */ case 106: /* 420_OPAQUE */
    case 110: /* NV11 */ case 130: /* P208 */ case 131: /* V208 */ case 132: /* V408 */
        return 1;
    }
    return 0;
}

static volatile long rejected;

typedef HRESULT (MSABI *ccr0_t)(void *, const void *, int, const void *, int, const void *, const void *, void **);
typedef HRESULT (MSABI *ccr12_t)(void *, const void *, int, const void *, int, const void *, void *, const void *, void **);
typedef HRESULT (MSABI *ccr3_t)(void *, const void *, int, const void *, int, const void *, void *, unsigned, const void *, const void *, void **);
typedef HRESULT (MSABI *cpr01_t)(void *, void *, uint64_t, const void *, int, const void *, const void *, void **);
typedef HRESULT (MSABI *cpr2_t)(void *, void *, uint64_t, const void *, int, const void *, unsigned, const void *, const void *, void **);

static ccr0_t o_ccr0; static ccr12_t o_ccr1, o_ccr2; static ccr3_t o_ccr3;
static cpr01_t o_cpr0, o_cpr1; static cpr2_t o_cpr2;

#define REJECT(ppv) do { if (ppv) *(ppv) = 0; __sync_fetch_and_add(&rejected, 1); return E_INVALIDARG; } while (0)

static MSABI HRESULT w_ccr0(void *s, const void *hp, int fl, const void *d, int st, const void *cv, const void *iid, void **ppv)
{ if (is_planar_yuv(d)) REJECT(ppv); return o_ccr0(s, hp, fl, d, st, cv, iid, ppv); }
static MSABI HRESULT w_ccr1(void *s, const void *hp, int fl, const void *d, int st, const void *cv, void *ps, const void *iid, void **ppv)
{ if (is_planar_yuv(d)) REJECT(ppv); return o_ccr1(s, hp, fl, d, st, cv, ps, iid, ppv); }
static MSABI HRESULT w_ccr2(void *s, const void *hp, int fl, const void *d, int st, const void *cv, void *ps, const void *iid, void **ppv)
{ if (is_planar_yuv(d)) REJECT(ppv); return o_ccr2(s, hp, fl, d, st, cv, ps, iid, ppv); }
static MSABI HRESULT w_ccr3(void *s, const void *hp, int fl, const void *d, int lay, const void *cv, void *ps, unsigned n, const void *fmts, const void *iid, void **ppv)
{ if (is_planar_yuv(d)) REJECT(ppv); return o_ccr3(s, hp, fl, d, lay, cv, ps, n, fmts, iid, ppv); }
static MSABI HRESULT w_cpr0(void *s, void *h, uint64_t off, const void *d, int st, const void *cv, const void *iid, void **ppv)
{ if (is_planar_yuv(d)) REJECT(ppv); return o_cpr0(s, h, off, d, st, cv, iid, ppv); }
static MSABI HRESULT w_cpr1(void *s, void *h, uint64_t off, const void *d, int st, const void *cv, const void *iid, void **ppv)
{ if (is_planar_yuv(d)) REJECT(ppv); return o_cpr1(s, h, off, d, st, cv, iid, ppv); }
static MSABI HRESULT w_cpr2(void *s, void *h, uint64_t off, const void *d, int lay, const void *cv, unsigned n, const void *fmts, const void *iid, void **ppv)
{ if (is_planar_yuv(d)) REJECT(ppv); return o_cpr2(s, h, off, d, lay, cv, n, fmts, iid, ppv); }

static const struct { const char *sym; void **orig; void *wrap; } hooks[] = {
    { "__ZN11D3D12Device23CreateCommittedResourceEPK21D3D12_HEAP_PROPERTIES16D3D12_HEAP_FLAGSPK19D3D12_RESOURCE_DESC21D3D12_RESOURCE_STATESPK17D3D12_CLEAR_VALUERK5_GUIDPPv", (void **)&o_ccr0, (void *)w_ccr0 },
    { "__ZN11D3D12Device24CreateCommittedResource1EPK21D3D12_HEAP_PROPERTIES16D3D12_HEAP_FLAGSPK19D3D12_RESOURCE_DESC21D3D12_RESOURCE_STATESPK17D3D12_CLEAR_VALUEP30ID3D12ProtectedResourceSessionRK5_GUIDPPv", (void **)&o_ccr1, (void *)w_ccr1 },
    { "__ZN11D3D12Device24CreateCommittedResource2EPK21D3D12_HEAP_PROPERTIES16D3D12_HEAP_FLAGSPK20D3D12_RESOURCE_DESC121D3D12_RESOURCE_STATESPK17D3D12_CLEAR_VALUEP30ID3D12ProtectedResourceSessionRK5_GUIDPPv", (void **)&o_ccr2, (void *)w_ccr2 },
    { "__ZN11D3D12Device24CreateCommittedResource3EPK21D3D12_HEAP_PROPERTIES16D3D12_HEAP_FLAGSPK20D3D12_RESOURCE_DESC120D3D12_BARRIER_LAYOUTPK17D3D12_CLEAR_VALUEP30ID3D12ProtectedResourceSessionjPK11DXGI_FORMATRK5_GUIDPPv", (void **)&o_ccr3, (void *)w_ccr3 },
    { "__ZN11D3D12Device20CreatePlacedResourceEP10ID3D12HeapyPK19D3D12_RESOURCE_DESC21D3D12_RESOURCE_STATESPK17D3D12_CLEAR_VALUERK5_GUIDPPv", (void **)&o_cpr0, (void *)w_cpr0 },
    { "__ZN11D3D12Device21CreatePlacedResource1EP10ID3D12HeapyPK20D3D12_RESOURCE_DESC121D3D12_RESOURCE_STATESPK17D3D12_CLEAR_VALUERK5_GUIDPPv", (void **)&o_cpr1, (void *)w_cpr1 },
    { "__ZN11D3D12Device21CreatePlacedResource2EP10ID3D12HeapyPK20D3D12_RESOURCE_DESC120D3D12_BARRIER_LAYOUTPK17D3D12_CLEAR_VALUEjPK11DXGI_FORMATRK5_GUIDPPv", (void **)&o_cpr2, (void *)w_cpr2 },
};
#define NHOOKS (sizeof(hooks) / sizeof(hooks[0]))
#define VTABLE_SYM "__ZTV11D3D12Device"
#define VTABLE_SCAN 512

/* Look up symbol values (unslid) in a loaded image's own symbol table. */
static int find_symbols(const struct mach_header_64 *mh, intptr_t slide, uintptr_t *vtable, uintptr_t *addrs)
{
    const struct load_command *lc = (const void *)(mh + 1);
    const struct symtab_command *st = NULL;
    const struct segment_command_64 *linkedit = NULL;
    const struct nlist_64 *syms;
    const char *strs;
    uint32_t i, j;
    int found = 0;

    for (i = 0; i < mh->ncmds; i++, lc = (const void *)((const char *)lc + lc->cmdsize))
    {
        if (lc->cmd == LC_SYMTAB) st = (const void *)lc;
        else if (lc->cmd == LC_SEGMENT_64 && !strcmp(((const struct segment_command_64 *)lc)->segname, "__LINKEDIT"))
            linkedit = (const void *)lc;
    }
    if (!st || !linkedit) return 0;
    syms = (const void *)(linkedit->vmaddr + slide + st->symoff - linkedit->fileoff);
    strs = (const char *)(linkedit->vmaddr + slide + st->stroff - linkedit->fileoff);
    *vtable = 0;
    for (i = 0; i < st->nsyms; i++)
    {
        const char *name;
        if ((syms[i].n_type & N_TYPE) != N_SECT || !syms[i].n_un.n_strx) continue;
        name = strs + syms[i].n_un.n_strx;
        if (!strcmp(name, VTABLE_SYM)) { *vtable = syms[i].n_value + slide; found++; continue; }
        for (j = 0; j < NHOOKS; j++)
            if (!addrs[j] && !strcmp(name, hooks[j].sym)) { addrs[j] = syms[i].n_value + slide; found++; }
    }
    return found;
}

static int patch_slot(uintptr_t *slot, uintptr_t value)
{
    uintptr_t page = (uintptr_t)slot & ~(uintptr_t)(vm_page_size - 1);
    if (mprotect((void *)page, vm_page_size, PROT_READ | PROT_WRITE) &&
        vm_protect(mach_task_self(), page, vm_page_size, FALSE, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY))
        return 0;
    *slot = value;
    mprotect((void *)page, vm_page_size, PROT_READ);
    return 1;
}

static void on_add_image(const struct mach_header *header, intptr_t slide)
{
    Dl_info info;
    uintptr_t vtable, addrs[NHOOKS] = {0}, *slots;
    unsigned i, j, patched = 0;

    if (header->magic != MH_MAGIC_64 || !dladdr(header, &info) || !info.dli_fname) return;
    if (!strstr(info.dli_fname, "D3DMetal.framework/")) return;
    if (!strstr(info.dli_fname, "/D3DMetal") || strstr(info.dli_fname, ".dylib")) return;
    if (!find_symbols((const struct mach_header_64 *)header, slide, &vtable, addrs) || !vtable)
    {
        fprintf(stderr, "gamify yuvguard: %s: D3D12Device vtable not found, not patched\n", info.dli_fname);
        return;
    }
    slots = (uintptr_t *)vtable;
    for (i = 0; i < VTABLE_SCAN; i++)
        for (j = 0; j < NHOOKS; j++)
            if (addrs[j] && slots[i] == addrs[j] && !*hooks[j].orig)
            {
                *hooks[j].orig = (void *)addrs[j];
                if (patch_slot(&slots[i], (uintptr_t)hooks[j].wrap)) patched++;
                else *hooks[j].orig = NULL;
            }
    fprintf(stderr, "gamify yuvguard: D3DMetal D3D12Device: %u of %u resource creation slots now refuse planar YUV formats\n",
            patched, (unsigned)NHOOKS);
}

__attribute__((constructor)) static void init(void)
{
    _dyld_register_func_for_add_image(on_add_image);
}

__attribute__((destructor)) static void fini(void)
{
    if (rejected) fprintf(stderr, "gamify yuvguard: refused %ld planar YUV texture(s)\n", rejected);
}
#endif /* __x86_64__: the arm64 slice is empty, so the library is harmless in native processes. */
