PROG = 7zipUninstall.exe
MY_FIXED = 1

!IFDEF Z7_64BIT_INSTALLER
CFLAGS = $(CFLAGS) -DZ7_64BIT_INSTALLER
!ENDIF

MAIN_OBJS = \
  $O\7zipUninstall.obj \

WIN11_OBJS = \
  $O\Win11SparsePkg.obj \

OBJS = \
  $(MAIN_OBJS) \
  $(WIN11_OBJS) \
  $O\resource.res

!include "../../../CPP/Build.mak"

$(MAIN_OBJS): $(*B).c
	$(COMPL_O1)
$(WIN11_OBJS): ../7zipInstall/$(*B).cpp
	$(COMPL_O1)
