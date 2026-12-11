/*
 * Resource IDs for xntsrvbwiz, the Bridge Service Setup Wizard.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

/* Pages, in order. */
#define IDD_INTRO 101
#define IDD_SESSION 102
#define IDD_ROUTES 103
#define IDD_WSL 104
#define IDD_TCP 105
#define IDD_SUMMARY 106
#define IDD_DISTROS 107 /* after IDD_WSL */
#define IDD_APPLY 108   /* after IDD_SUMMARY */

#define IDC_SESSION 1010
#define IDC_ROUTE_WSL 1020
#define IDC_ROUTE_TCP 1021
#define IDC_WSL_AUDIO 1030
#define IDC_WSL_ENC2 1031 /* the three radio buttons, in this order */
#define IDC_WSL_ENC1 1032
#define IDC_WSL_ENC0 1033
#define IDC_WSL_WARNICON 1034 /* the warning while unencrypted is accepted */
#define IDC_WSL_WARNTEXT 1035
#define IDC_TCP_AUDIO 1040
#define IDC_TCP_ENC2 1041
#define IDC_TCP_ENC1 1042
#define IDC_TCP_ENC0 1043
#define IDC_TCP_FOLDER 1044
#define IDC_TCP_LINK 1045
#define IDC_TCP_WARNICON 1046
#define IDC_TCP_WARNTEXT 1047
#define IDC_SUMMARY_LIST 1050
#define IDC_DISTRO_LIST 1060
#define IDC_DISTRO_DEFAULT 1061
#define IDC_DISTRO_INSTALL 1062 /* the two radio buttons, in this order */
#define IDC_DISTRO_LATER 1063
#define IDC_DISTRO_NETICON 1064
#define IDC_DISTRO_NOTE 1065
#define IDC_APPLY_LOG 1070
#define IDC_APPLY_PROGRESS 1071

/* Strings. */
#define IDS_TITLE 1
#define IDS_HEAD_INTRO 2
#define IDS_HEAD_SESSION 3
#define IDS_HEAD_ROUTES 4
#define IDS_HEAD_WSL 5
#define IDS_HEAD_TCP 6
#define IDS_HEAD_SUMMARY 7
#define IDS_ENC2 17
#define IDS_ENC1 18
#define IDS_ENC0 19
#define IDS_DONE 21
#define IDS_DONE_TCP 22
#define IDS_CANCELLED 23
#define IDS_FAILED 24
#define IDS_NO_REGISTER 25
#define IDS_DOCS_LANGUAGE 26
#define IDS_NOTHING 27
#define IDS_HEAD_DISTROS 30
#define IDS_HEAD_APPLY 31
#define IDS_APPLY_SERVICES 34
#define IDS_APPLY_OK 35
#define IDS_APPLY_BRIDGE 36
#define IDS_APPLY_BRIDGE_FAILED 37
#define IDS_PROBLEM_NETWORK 38
#define IDS_PROBLEM_WSL1 39
#define IDS_PROBLEM_WSLG 40
#define IDS_PROBLEM_NOSCRIPT 41
#define IDS_PROBLEM_NOWSL 42
#define IDS_DONE_PROBLEMS 43
#define IDS_DISTRO_AUTOMATIC 44
#define IDS_DISTRO_WSL1 45
#define IDS_DISTRO_WSLDEFAULT 46
#define IDS_DISTRO_NOWSL 47
#define IDS_DISTRO_NONE 48
#define IDS_DISTRO_COL_NAME 49
#define IDS_DISTRO_COL_VERSION 50
#define IDS_DISTRO_COL_NOTE 51
#define IDS_APPLY_BUTTON 52
#define IDS_NEXT_BUTTON 53
#define IDS_SH_SESSION 60 /* summary: headings, bullets, warnings */
#define IDS_SH_WSL 61
#define IDS_SH_TCP 62
#define IDS_SB_SESSION_ON 63
#define IDS_SB_SESSION_OFF 64
#define IDS_SB_OFF 65
#define IDS_SB_ON_WSL 66
#define IDS_SB_ON_TCP 67
#define IDS_SB_SOUND_ON 68
#define IDS_SB_SOUND_OFF 69
#define IDS_SB_ENCRYPTION 70
#define IDS_SB_BRIDGE 71
#define IDS_SB_BRIDGE_LATER 72
#define IDS_SB_BRIDGE_NONE 73
#define IDS_SB_DEFAULT 74
#define IDS_SW_UNENCRYPTED 75
