// ui_model: data classes (see ui_model.h)
#include "ui_model.h"
#include "ui_text.h"

static HBufC8* Utf8CopyL(const char* aS)
    {
    if (!aS) return HBufC8::NewL(0);
    return TPtrC8((const TUint8*)aS, User::StringLength((const TUint8*)aS)).AllocL();
    }

CUiItem* CUiItem::NewL(TInt aKind, const char* aId, const char* aTitle, const char* aArtist,
                       const char* aAlbum, const char* aSub, const char* aThumb, TInt aDurSecs)
    {
    CUiItem* self = new (ELeave) CUiItem;
    CleanupStack::PushL(self);
    self->iKind = aKind;
    self->iId = Utf8CopyL(aId);
    self->iTitle = UiTextL(aTitle);
    self->iArtist = UiTextL(aArtist);
    self->iAlbum = UiTextL(aAlbum);
    self->iSub = UiTextL(aSub);
    self->iThumb = Utf8CopyL(aThumb);
    self->iDurSecs = aDurSecs;
    CleanupStack::Pop(self);
    return self;
    }

CUiItem::~CUiItem()
    {
    delete iId;
    delete iTitle;
    delete iArtist;
    delete iAlbum;
    delete iSub;
    delete iThumb;
    delete iPlid;
    delete iParams;
    delete iRawTitle;
    delete iRawArtist;
    delete iAvatar;
    delete iBadge;
    }

static HBufC8* CopyOrNullL(const HBufC8* aS) { return aS ? aS->AllocL() : NULL; }

CUiItem* CUiItem::CloneL() const
    {
    CUiItem* c = new (ELeave) CUiItem;
    CleanupStack::PushL(c);
    c->iKind = iKind;
    c->iId = iId->AllocL();
    c->iTitle = iTitle->AllocL();
    c->iArtist = iArtist->AllocL();
    c->iAlbum = iAlbum->AllocL();
    c->iSub = iSub->AllocL();
    c->iThumb = iThumb->AllocL();
    c->iDurSecs = iDurSecs;
    c->iColor = iColor;
    c->iPlid = CopyOrNullL(iPlid);
    c->iParams = CopyOrNullL(iParams);
    c->iRawTitle = CopyOrNullL(iRawTitle);
    c->iRawArtist = CopyOrNullL(iRawArtist);
    c->iAvatar = CopyOrNullL(iAvatar);
    if (iBadge) c->iBadge = iBadge->AllocL();
    CleanupStack::Pop(c);
    return c;
    }

CUiRow* CUiRow::NewLC(TInt aArg, const TDesC& aTitle, const TDesC& aSub, TInt aIcon)
    {
    CUiRow* r = new (ELeave) CUiRow;
    CleanupStack::PushL(r);
    r->iArg = aArg;
    r->iIcon = aIcon;
    r->iTitle = aTitle.AllocL();
    r->iSub = aSub.AllocL();
    return r;
    }

CUiRow::~CUiRow()
    {
    delete iTitle;
    delete iSub;
    }

CUiShelf* CUiShelf::NewL(const char* aTitle, TInt aStyle)
    {
    CUiShelf* self = new (ELeave) CUiShelf;
    CleanupStack::PushL(self);
    self->iTitle = UiTextL(aTitle);
    self->iStyle = aStyle;
    CleanupStack::Pop(self);
    return self;
    }

CUiShelf::~CUiShelf()
    {
    delete iTitle;
    delete iStrap;
    iItems.ResetAndDestroy();
    }

CUiLyrics::~CUiLyrics()
    {
    iTimes.Close();
    iLines.ResetAndDestroy();
    }

void CUiLyrics::AppendL(TInt aMs, const char* aLine)
    {
    HBufC* l = UiTextL(aLine);
    CleanupStack::PushL(l);
    iLines.AppendL(l);
    CleanupStack::Pop(l);
    iTimes.AppendL(aMs);
    }

// ------------------------------------------------------------------ watch screen info
CUiWatchInfo::CUiWatchInfo()
    : iItem(NULL), iViews(NULL), iAge(NULL), iChannel(NULL), iSubs(NULL), iLikes(NULL), iDesc(NULL),
      iAvatar(NULL), iChannelId(NULL), iLike(0), iSubscribed(-1), iSaved(EFalse), iSignedIn(EFalse),
      iAutoplay(EFalse), iLoaded(EFalse), iNextLoading(EFalse), iNext(NULL),
      iComments(EFalse), iCommentsState(ELoadNone), iCommentsMsg(NULL), iCommentList(NULL)
    {
    }

CUiWatchInfo::~CUiWatchInfo()
    {
    delete iItem;
    delete iViews;
    delete iAge;
    delete iChannel;
    delete iSubs;
    delete iLikes;
    delete iDesc;
    delete iAvatar;
    delete iChannelId;
    delete iCommentsMsg;
    }

void CUiWatchInfo::SetL(HBufC*& aDst, const TDesC& aText)
    {
    HBufC* b = aText.AllocL();
    delete aDst;
    aDst = b;
    }

void CUiWatchInfo::Set8L(HBufC8*& aDst, const TDesC8& aText)
    {
    HBufC8* b = aText.AllocL();
    delete aDst;
    aDst = b;
    }

void CUiWatchInfo::ResetL(const CUiItem& aItem)
    {
    CUiItem* it = aItem.CloneL();
    delete iItem;
    iItem = it;
    SetL(iViews, KNullDesC);
    SetL(iAge, KNullDesC);
    SetL(iChannel, *it->iArtist);
    SetL(iSubs, KNullDesC);
    SetL(iLikes, KNullDesC);
    SetL(iDesc, KNullDesC);
    if (it->iAvatar) Set8L(iAvatar, *it->iAvatar);
    else Set8L(iAvatar, KNullDesC8);
    Set8L(iChannelId, KNullDesC8);
    iLike = 0;
    iSubscribed = -1;
    iLoaded = EFalse;
    iNextLoading = ETrue;
    }
