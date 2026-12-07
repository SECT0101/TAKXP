/* menus */
#define IDM_MAIN        100
#define IDM_SETTINGS    101
#define IDM_MAPIMG      102
#define IDM_EXIT        103
#define IDM_ZOOMIN      104
#define IDM_ZOOMOUT     105
#define IDM_CENTERME    106
#define IDM_CENTERSEL   107
#define IDM_ABOUT       108
#define IDM_CLEARCHAT   109
#define IDM_TLS         110
#define IDM_MAPSET      111
#define IDM_BULK        112
#define IDM_IMPORT      113
#define IDM_CLEAROV     114
#define IDM_FOLLOW      115
#define IDM_TRACKUP     116
#define IDM_NIGHT       117
#define IDM_RINGS       118
#define IDM_TRAILS      119
#define IDM_MEASURE     120
#define IDM_BIGBTN      121
#define IDM_SHOWLIST    122
#define IDM_SHOWCHAT    123
#define IDM_ACK_ALERTS  124
#define IDM_ALERT_911   125
#define IDM_ALERT_TIC   126
#define IDM_ALERT_RING  127
#define IDM_ALERT_CANCEL 128
#define IDM_UPDATE_BUTTONS 129
#define IDM_CHAT_WITH   130
#define IDM_DROP_HOSTILE 131
#define IDM_DROP_HOSTVEH 132
#define IDM_DROP_UNKNOWN 133
#define IDM_DROP_NEUTRAL 134
#define IDM_DROP_FRIEND  135
#define IDM_DROP_WAYPOINT 136
#define IDM_MEASURE_FROM 137
#define IDM_CENTER_HERE 138
#define IDM_COPY_COORD  139
#define IDM_DELETE_MARKER 140
#define IDM_MEASURE_TO  141
#define IDM_DROP_ME_BASE 150
#define IDM_DROP_CTR_BASE 160
#define IDM_LIST_CENTER 170
#define IDM_LIST_CHAT   171
#define IDM_LIST_DELETE 172
#define IDM_LIST_MEASURE 173

/* settings dialog */
#define IDD_SETTINGS    200
#define IDC_CALLSIGN    201
#define IDC_TEAM        202
#define IDC_ROLE        203
#define IDC_INTERVAL    204
#define IDC_UNITS       205
#define IDC_MESH        206
#define IDC_TCP         207
#define IDC_HOST        208
#define IDC_PORT        209
#define IDC_POSMAN      210
#define IDC_POSGPS      211
#define IDC_LAT         212
#define IDC_LON         213
#define IDC_COM         214
#define IDC_BAUD        215
#define IDC_USETLS      216
#define IDC_CERTS       217
#define IDC_SOUNDS      218
#define IDC_LOGCOT      219
#define IDC_REMOVEMIN   220

/* map image */
#define IDD_MAPIMG      300
#define IDC_MAPPATH     301
#define IDC_BROWSE      302
#define IDC_MAPN        303
#define IDC_MAPS        304
#define IDC_MAPW        305
#define IDC_MAPE        306
#define IDC_MAPCLEAR    307

/* TLS */
#define IDD_TLS         320
#define IDC_CAFILE      321
#define IDC_CABROWSE    322
#define IDC_CERTFILE    323
#define IDC_CERTBROWSE  324
#define IDC_KEYFILE     325
#define IDC_KEYBROWSE   326
#define IDC_VERIFYNAME  327
#define IDC_INSECURE    328

/* map settings */
#define IDD_MAPSET      340
#define IDC_LAYER       341
#define IDC_SRC_DIRECT  342
#define IDC_SRC_PROXY   343
#define IDC_SRC_OFFLINE 344
#define IDC_PROXYURL    345

/* bulk download */
#define IDD_BULK        360
#define IDC_BULKAREA    361
#define IDC_BULKZ0      362
#define IDC_BULKZ1      363
#define IDC_BULKEST     364
#define IDC_BULKSTART   365
#define IDC_BULKSTOP    366
#define IDC_BULKPROG    367
#define IDC_BULKLAYER   368
#define IDC_BULKHEAD    369
#define IDC_BULKWIDTH   370
#define IDC_BULKWLBL    371
#define IDC_DEVICE      395

/* marker name */
#define IDD_MARK        380
#define IDC_MARKNAME    381
#define IDC_MARKREM     382

/* main window controls */
#define IDC_TB_FIRST    400
#define IDC_TB_ZIN      400
#define IDC_TB_ZOUT     401
#define IDC_TB_FOLLOW   402
#define IDC_TB_TRACK    403
#define IDC_TB_NIGHT    404
#define IDC_TB_RINGS    405
#define IDC_TB_MEASURE  406
#define IDC_TB_TRAILS   407
#define IDC_TB_DRAW     408
#define IDC_TB_MARK     409
#define IDC_TB_GOTO     410
#define IDC_TB_911      411
#define IDC_TB_COUNT    12
#define IDC_LIST        420
#define IDC_CHATLIST    421
#define IDC_CHATEDIT    422
#define IDC_SEND        423
#define IDC_STATUS      424
#define IDC_MAP         425
#define IDC_CHATTO      426

#define IDM_PKGS        180
#define IDM_ICONIMPORT  181

/* TLS dialog additions */
#define IDC_APIPORT     329
#define IDC_APIHTTPS    330

/* marker dialog additions */
#define IDC_MARKICON    383
#define IDC_MARKICONTXT 384

/* data packages */
#define IDD_PKGS        500
#define IDC_PKGLIST     501
#define IDC_PKGREFRESH  502
#define IDC_PKGGET      503
#define IDC_PKGSTATUS   504

/* icon picker */
#define IDD_ICONPICK    520
#define IDC_ICONSETS    521
#define IDC_ICONLIST    522
#define IDC_ICONNONE    523

/* 2.1.0 */
#define IDM_SENDPKG     182
#define IDM_RADIO       183
#define IDM_HYDRO       184
#define IDM_GOTO        185
#define IDM_NAV_STOP    186
#define IDM_NAV_HERE    187
#define IDM_NAV_CONTACT 188
#define IDM_SHAPE_FENCE 189
#define IDM_SHAPE_DELETE 190
#define IDM_DRAW_FINISH 191
#define IDM_DRAW_UNDO   192
#define IDM_DRAW_CANCEL 193
#define IDM_DRAW_LINE   194
#define IDM_DRAW_AREA   195
#define IDM_DRAW_BOX    196
#define IDM_DRAW_CIRCLE 197
#define IDM_LIST_NAV    198

#define IDC_GPSCLOCK    221
#define IDC_GATEWAY     222
#define IDC_GATEWAYALL  223
#define IDC_GEOFENCE    224
#define IDC_HYDRO       346

#define IDD_GOTO        540
#define IDC_GOTOTEXT    541
#define IDC_GOTOMARK    542
#define IDC_GOTONAV     543

#define IDD_CHANNELS    620
#define IDC_CHLIST      621
#define IDC_CHREFRESH   622
#define IDC_CHAPPLY     623
#define IDC_CHSTATUS    624
#define IDM_CHANNELS    199

#define IDD_ENROLL      630
#define IDC_ENHOST      631
#define IDC_ENPORT      632
#define IDC_ENUSER      633
#define IDC_ENPASS      634
#define IDC_ENGO        635
#define IDC_ENSTATUS    636
#define IDM_ENROLL      200

#define IDC_TAB_USERS   427
#define IDC_TAB_ITEMS   428
#define IDC_DARKTHEME   429
#define IDC_ALERTSET    430
#define IDM_ALERTSET    201

#define IDD_ALERTS      640
#define IDC_AL_REPEAT   641
#define IDC_AL_FENCEWHO 642
#define IDC_AL_NOTE     643
#define IDC_AL_FIRST    650   /* 650..673: 6 rows x (check, file, browse, test) */

#define IDD_SHAPE       550
#define IDC_SHNAME      551
#define IDC_SHCOLOR     552
#define IDC_SHFILL      553
#define IDC_SHFENCE     554

#define IDD_SENDPKG     560
#define IDC_SPNAME      561
#define IDC_SPMARKERS   562
#define IDC_SPSHAPES    563
#define IDC_SPFILE      564
#define IDC_SPBROWSE    565
#define IDC_SPRECIP     566
#define IDC_SPSERVER    567

#define IDD_RADIO       580
#define IDC_RDON        581
#define IDC_RDCOM       582
#define IDC_RDBAUD      583
#define IDC_RDHAM       584
#define IDC_RDGOV       585
#define IDC_RDCALL      586
#define IDC_RDDEST      587
#define IDC_RDPATH      588
#define IDC_RDINT       589
#define IDC_RDFMT       590
#define IDC_RDKISS      591
/* branding */
#define IDI_APP       1
#define IDB_LOGO        600
#define IDB_LOGON       601
#define IDD_ABOUT       610
#define IDC_ABOUTLOGO   611
#define IDC_ABOUTTXT    612

/* routing */
#define IDM_ROUTE_HERE    260
#define IDM_ROUTE_CONTACT 261
#define IDM_ROUTE_STOP    262
#define IDM_ROUTE_FOLLOW  263
#define IDM_ROUTE_SEL     264
#define IDM_DRAW_ROUTE    265
#define IDM_ROUTE_LIST    266
#define IDM_ROADS_DL      267
#define IDM_ROUTE_SET     268
#define IDM_LIST_ROUTE    269
#define IDM_LABELS_ALL    270
#define IDM_LABELS_AUTO   271
#define IDM_LABELS_OFF    272
#define IDM_LABELS_NEXT   273
#define IDM_LISTCOLS      274
#define IDM_ROUTE_TILES   275
#define IDD_ROUTELIST     700
#define IDC_RL_SUM        701
#define IDC_RL_LIST       702
#define IDD_ROUTESET      705
#define IDC_RS_MODE       706
#define IDC_RS_SERVER     707
#define IDC_RS_MAPDATA    708
#define IDC_RS_DRIVING    709
#define IDC_RS_DEFAULTS   710
#define IDD_ROADS         715
#define IDC_RD_AREA       716
#define IDC_RD_REGION     717
#define IDC_RD_REGIONNAME 718
#define IDC_RD_INFO       719
#define IDC_RD_STATUS     720
#define IDC_RD_GO         721

/* TAK XP additions */
#define IDM_TABLET      276
#define IDM_KEYBOARD    277
#define IDM_SMOOTH      278
#define IDM_PHOTOS      279
#define IDM_VIDEOS      280
#define IDM_MISSIONS    281
#define IDM_MESHT       282
#define IDM_QUICKSET    283
#define IDM_WATCH       284
#define IDM_LIST_WATCH  285
#define IDM_LIST_PHOTO  286
#define IDM_WATCH_CONTACT 287
#define IDM_PHOTO_CONTACT 288
#define IDM_PORTRAIT    289

#define IDC_KBD         431
#define IDC_QUICK0      432       /* 432..437 */
#define QUICK_MAX       6

#define IDD_MESHT       730
#define IDC_MT_ON       731
#define IDC_MT_COM      732
#define IDC_MT_CHAN     733
#define IDC_MT_INT      734
#define IDC_MT_NODES    735
#define IDC_MT_TEXT     736

#define IDD_PHOTOS      740
#define IDC_PH_LIST     741
#define IDC_PH_VIEW     742
#define IDC_PH_OPEN     743
#define IDC_PH_SHOW     744
#define IDC_PH_FOLDER   745
#define IDC_PH_INFO     746

#define IDD_VIDEOS      750
#define IDC_VD_LIST     751
#define IDC_VD_URL      752
#define IDC_VD_WATCH    753
#define IDC_VD_NOTE     754
#define IDC_VD_VLC      755

#define IDD_MISSIONS    760
#define IDC_MS_LIST     761
#define IDC_MS_REFRESH  762
#define IDC_MS_JOIN     763
#define IDC_MS_LEAVE    764
#define IDC_MS_SYNC     765
#define IDC_MS_STATUS   766

#define IDD_QUICK       770
#define IDC_QR_TEXT     771
