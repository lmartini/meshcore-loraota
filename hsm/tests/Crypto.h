#pragma once
#include "Frame.h"
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdexcept>

// Ephemeral Linux adapter. Each simulated direction has its own fresh key.
// A hardware adapter must provide persistent counter reservation and replay state.
class LinuxKey : public hsm::Protection {
  uint8_t key[32];
public:
  LinuxKey() {
    if (RAND_bytes(key,sizeof(key))!=1) throw std::runtime_error("RAND_bytes");
  }
  bool crypt(bool seal, uint8_t* h, unsigned size) override {
    auto* c=EVP_CIPHER_CTX_new();
    if (!c) return false;
    uint8_t nonce[12]{};
    memcpy(nonce+4,h+8,8);
    uint8_t* body=h+20;
    uint8_t* tag=body+size;
    int n=0;
    bool ok=EVP_CipherInit_ex(c,EVP_chacha20_poly1305(),nullptr,key,nonce,seal)==1 &&
        EVP_CipherUpdate(c,nullptr,&n,h,20)==1 &&
        EVP_CipherUpdate(c,body,&n,body,size)==1 &&
        (seal || EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_AEAD_SET_TAG,16,tag)==1) &&
        EVP_CipherFinal_ex(c,body+n,&n)==1 &&
        (!seal || EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_AEAD_GET_TAG,16,tag)==1);
    EVP_CIPHER_CTX_free(c);
    return ok;
  }
};

struct Wire {
  hsm::Channel state;
  LinuxKey key;
  Wire() { state.next=1; state.limit=UINT64_MAX; }
  // A frame erased on air still consumes its transmit counter.
  void drop(const hsm::Frame& f) {
    hsm::Packet p;
    if (!state.encode(f,p,key)) throw std::runtime_error("frame encode");
  }
  hsm::Frame pass(const hsm::Frame& f) {
    hsm::Packet p;
    hsm::Frame result;
    if (!state.encode(f,p,key) ||
        !state.decode(p,result,key,f.session,f.link,f.revision))
      throw std::runtime_error("frame failed authentication or decoding");
    return result;
  }
};
