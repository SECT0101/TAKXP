#!/usr/bin/env python3
"""Teach BearSSL's X.509 checker about a critical Extended Key Usage.

Stock BearSSL rejects any certificate with a critical Extended Key Usage
extension (BR_ERR_X509_CRITICAL_EXTENSION, "TLS error 57"). Some private
TAK PKIs mark it critical on the server certificate. With this patch a
critical EKU on the server's own certificate must list serverAuth (or
anyExtendedKeyUsage); on CA certificates it is ignored, as RFC 5280 allows.

Usage: python3 patch_bearssl_eku.py /path/to/BearSSL
Edits src/x509/x509_minimal.t0 and regenerates src/x509/x509_minimal.c
with BearSSL's own T0Comp.exe (needs mono). Safe to run twice.
"""
import os, subprocess, sys

B = sys.argv[1] if len(sys.argv) > 1 else '../bearssl'
T0 = os.path.join(B, 'src', 'x509', 'x509_minimal.t0')
s = open(T0).read()
if 'process-EKU' in s:
    print('x509_minimal.t0 already patched')
else:
    oids = ('OID: subjectAltName        2.5.29.17\n')
    assert oids in s
    s = s.replace(oids, oids +
        'OID: extendedKeyUsage      2.5.29.37\n'
        'OID: anyExtendedKeyUsage   2.5.29.37.0\n'
        'OID: id-kp-serverAuth      1.3.6.1.5.5.7.3.1\n', 1)

    word = ('\\ Process a Subject Alt Name extension.')
    assert word in s
    s = s.replace(word,
        '\\ Process a critical Extended Key Usage extension on the EE (TAK98/DOS TAK patch):\n'
        '\\ it must allow TLS server authentication.\n'
        ': process-EKU ( lim -- lim )\n'
        '\t0 { ok }\n'
        '\tread-sequence-open\n'
        '\tbegin dup while\n'
        '\t\tread-OID if\n'
        '\t\t\tid-kp-serverAuth eqOID if -1 >ok then\n'
        '\t\t\tanyExtendedKeyUsage eqOID if -1 >ok then\n'
        '\t\tthen\n'
        '\trepeat\n'
        '\tclose-elt\n'
        '\tok ifnot ERR_X509_FORBIDDEN_KEY_USAGE fail then ;\n\n' + word, 1)

    disp = ('\t\t\t\tcertificatePolicies eqOID uf\n')
    assert disp in s
    s = s.replace(disp,
        '\t\t\t\textendedKeyUsage eqOID uf\n'
        '\t\t\t\t\tcritical ee and if\n'
        '\t\t\t\t\t\tprocess-EKU\n'
        '\t\t\t\t\telse\n'
        '\t\t\t\t\t\tskip-remaining\n'
        '\t\t\t\t\tthen\n'
        '\t\t\t\tenduf\n\n' + disp, 1)
    open(T0, 'w').write(s)
    print('x509_minimal.t0 patched')

subprocess.check_call(['mono', 'T0Comp.exe', '-o', 'src/x509/x509_minimal', '-r', 'br_x509_minimal',
                       'src/x509/asn1.t0', 'src/x509/x509_minimal.t0'], cwd=B)
print('x509_minimal.c regenerated')
