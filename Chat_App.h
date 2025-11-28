
// Chat_App.h : main header file for the PROJECT_NAME application
//

#pragma once

#ifndef __AFXWIN_H__
	#error "include 'pch.h' before including this file for PCH"
#endif

#include "resource.h"	


// CChatAppApp:
// See Chat_App.cpp for the implementation of this class
//

class CChatAppApp : public CWinApp
{
public:
	CChatAppApp();

// Overrides
public:
	virtual BOOL InitInstance();

// Implementation

	DECLARE_MESSAGE_MAP()
};

extern CChatAppApp theApp;
