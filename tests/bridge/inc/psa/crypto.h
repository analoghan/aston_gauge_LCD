#pragma once
#include <CommonCrypto/CommonHMAC.h>
typedef int psa_status_t; typedef std::string *psa_key_id_t; struct psa_key_attributes_t{};
#define PSA_SUCCESS 0
#define PSA_KEY_ATTRIBUTES_INIT {}
#define PSA_KEY_TYPE_HMAC 0
#define PSA_KEY_USAGE_SIGN_MESSAGE 0
#define PSA_ALG_SHA_256 0
#define PSA_ALG_HMAC(x) 0
#define psa_set_key_type(a,b)
#define psa_set_key_usage_flags(a,b)
#define psa_set_key_algorithm(a,b)
inline int psa_crypto_init(){return 0;}
inline int psa_import_key(psa_key_attributes_t*,const uint8_t*k,size_t n,psa_key_id_t*o){*o=new std::string((const char*)k,n);return 0;}
struct psa_mac_operation_t{CCHmacContext c;};
#define PSA_MAC_OPERATION_INIT {}
inline int psa_mac_sign_setup(psa_mac_operation_t*o,psa_key_id_t k,int){CCHmacInit(&o->c,kCCHmacAlgSHA256,k->data(),k->size());return 0;}
inline int psa_mac_update(psa_mac_operation_t*o,const uint8_t*d,size_t n){CCHmacUpdate(&o->c,d,n);return 0;}
inline int psa_mac_sign_finish(psa_mac_operation_t*o,uint8_t*r,size_t,size_t*l){CCHmacFinal(&o->c,r);*l=32;return 0;}
inline void psa_mac_abort(psa_mac_operation_t*){}
inline void psa_destroy_key(psa_key_id_t k){delete k;}
