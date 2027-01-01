/* The part of the Windows SDK's natupnp.h that net_upnp.c uses, for mingw, which has no such header: the three interfaces' functions in
 * their order (written from Microsoft's public documentation; the Windows SDK's own header is used with MSVC). */
#ifndef PLAT_MINGW_NATUPNP_H
#define PLAT_MINGW_NATUPNP_H
#include <ole2.h>
#include <oleauto.h>
#define NATUPNP_DISPATCH(T) HRESULT (STDMETHODCALLTYPE *QueryInterface)(T *, REFIID, void **); ULONG (STDMETHODCALLTYPE *AddRef)(T *); ULONG (STDMETHODCALLTYPE *Release)(T *); \
    void *GetTypeInfoCount, *GetTypeInfo, *GetIDsOfNames, *Invoke;
typedef struct IUPnPNAT IUPnPNAT;
typedef struct IStaticPortMappingCollection IStaticPortMappingCollection;
typedef struct IStaticPortMapping IStaticPortMapping;
struct IUPnPNAT { const struct { NATUPNP_DISPATCH(IUPnPNAT)
    HRESULT (STDMETHODCALLTYPE *get_StaticPortMappingCollection)(IUPnPNAT *, IStaticPortMappingCollection **); void *get_DynamicPortMappingCollection, *get_NATEventManager; } *lpVtbl; };
struct IStaticPortMappingCollection { const struct { NATUPNP_DISPATCH(IStaticPortMappingCollection)
    void *get__NewEnum, *get_Item; HRESULT (STDMETHODCALLTYPE *get_Count)(IStaticPortMappingCollection *, long *); HRESULT (STDMETHODCALLTYPE *Remove)(IStaticPortMappingCollection *, long, BSTR);
    HRESULT (STDMETHODCALLTYPE *Add)(IStaticPortMappingCollection *, long, BSTR, long, BSTR, VARIANT_BOOL, BSTR, IStaticPortMapping **); } *lpVtbl; };
struct IStaticPortMapping { const struct { NATUPNP_DISPATCH(IStaticPortMapping)
    HRESULT (STDMETHODCALLTYPE *get_ExternalIPAddress)(IStaticPortMapping *, BSTR *); void *rest[10]; } *lpVtbl; };
#define IUPnPNAT_get_StaticPortMappingCollection(t, c) (t)->lpVtbl->get_StaticPortMappingCollection(t, c)
#define IUPnPNAT_Release(t) (t)->lpVtbl->Release(t)
#define IStaticPortMappingCollection_get_Count(t, n) (t)->lpVtbl->get_Count(t, n)
#define IStaticPortMappingCollection_Remove(t, p, b) (t)->lpVtbl->Remove(t, p, b)
#define IStaticPortMappingCollection_Add(t, a, b, c, d, e, f, g) (t)->lpVtbl->Add(t, a, b, c, d, e, f, g)
#define IStaticPortMappingCollection_Release(t) (t)->lpVtbl->Release(t)
#define IStaticPortMapping_get_ExternalIPAddress(t, b) (t)->lpVtbl->get_ExternalIPAddress(t, b)
#define IStaticPortMapping_Release(t) (t)->lpVtbl->Release(t)
#endif
