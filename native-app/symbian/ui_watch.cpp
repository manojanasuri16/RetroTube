// ui_watch: see ui_watch.h
#include "ui_watch.h"
#include "ui_view.h"
#include "ui_log.h"

const TInt KWTileH = 256;
const TInt KWTileSlots = 6;
const TInt KWFrameUs = 16667;
const TUint32 KPill = 0x272727;
const TUint32 KPillDown = 0x3F3F3F;

enum { EPressDesc = 0, EPressBtn, EPressOpen, EPressMenu };
const TInt KComMaxLines = 14;       // a long comment shows its start

CUiWatch* CUiWatch::NewL(CUiView& aView)
    {
    CUiWatch* self = new (ELeave) CUiWatch(aView);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

CUiWatch::CUiWatch(CUiView& aView) : iView(aView), iPressAct(-1)
    {
    }

void CUiWatch::ConstructL()
    {
    iTimer = CUiFrameTimer::NewL(*this, KWFrameUs);
    }

CUiWatch::~CUiWatch()
    {
    delete iTimer;
    Free();
    iRows.Close();
    iPills.Close();
    delete iShownId;
    }

void CUiWatch::Free()
    {
    delete iTiles; iTiles = NULL;
    delete iCanvas; iCanvas = NULL;
    }

TInt CUiWatch::U(TInt v) const { return iView.U(v); }

// ------------------------------------------------------------------ the screen's side
void CUiWatch::PanelAttach(MVideoPanelHost* aHost)
    {
    iHost = aHost;
    if (!aHost)
        {
        // the video screen closed: stop and give the memory back
        if (iTimer) iTimer->Stop();
        iDown = EFalse;
        iPressAct = -1;
        Free();
        iSize = TSize();
        }
    }

void CUiWatch::PanelResize(const TSize& aSize)
    {
    if (aSize == iSize && (iCanvas || aSize.iWidth <= 0)) return;
    Free();
    iSize = aSize;
    if (aSize.iWidth <= 0 || aSize.iHeight <= 0) { if (iTimer) iTimer->Stop(); return; }
    TRAPD(err, iCanvas = CUiCanvas::NewL(aSize, iView.Mode());
               iTiles = CUiTiles::NewL(aSize.iWidth, KWTileH, KWTileSlots, iView.Mode(), iView.Fonts(), *this));
    if (err != KErrNone)
        {
        UiLog(_L("watch: no memory for the list (%d)"), err);
        Free();
        return;
        }
    iTiles->SetBg(KUiBg);
    Rebuild();
    }

CFbsBitmap* CUiWatch::PanelBitmap()
    {
    return iCanvas ? iCanvas->Bitmap() : NULL;
    }

CFbsBitmap* CUiWatch::PanelPoster(TInt aW)
    {
    if (!iInfo || !iInfo->iItem || !iInfo->iItem->iThumb->Length()) return NULL;
    return iView.Thumbs().Get(*iInfo->iItem->iThumb, CUiThumbs::Wide(aW), EFalse);
    }

CUiFonts* CUiWatch::PanelFonts()
    {
    return &iView.Fonts();
    }

TDisplayMode CUiWatch::PanelMode()
    {
    return iView.Mode();
    }

// ------------------------------------------------------------------ the model's side
void CUiWatch::SetInfo(const CUiWatchInfo* aInfo)
    {
    iInfo = aInfo;
    if (!aInfo || !aInfo->iItem)
        {
        iInfo = NULL;
        iRows.Reset();
        iTotal = 0;
        delete iShownId;            // the next video opens at the top
        iShownId = NULL;
        return;
        }
    if (!iShownId || *iShownId != *aInfo->iItem->iId)
        {
        // a new video: back to the top, the description folded
        delete iShownId;
        iShownId = aInfo->iItem->iId->Alloc();
        iScroll.Stop();
        iScroll.SetPos(0);
        iPillScroll.Stop();
        iPillScroll.SetPos(0);
        iExpanded = EFalse;
        iPressAct = -1;
        iShowingComments = EFalse;
        iMainScroll = 0;
        // the poster for the loading screen (fetched here, never while drawing)
        if (iInfo->iItem->iThumb->Length())
            iView.Thumbs().Get(*iInfo->iItem->iThumb, CUiThumbs::Wide(iView.W()), ETrue);
        }
    TBool com = aInfo->iComments;
    if (com != iShowingComments)
        {
        // into the comments: from their top; back: where the list was
        iShowingComments = com;
        iScroll.Stop();
        iPressAct = -1;
        iDown = EFalse;
        if (com) { iMainScroll = iScroll.Pos(); iScroll.SetPos(0); }
        Rebuild();
        if (!com) iScroll.SetPos(iMainScroll);
        if (iTiles) iTiles->InvalidateAll();
        Kick();
        return;
        }
    Rebuild();
    }

void CUiWatch::ThumbReady(const TDesC8& aUrl)
    {
    if (!iInfo || !iInfo->iItem) return;
    if (*iInfo->iItem->iThumb == aUrl && iHost) iHost->PanelRedrawAll();
    if (!iTiles) return;
    TBool hit = EFalse;
    for (TInt r = 0; r < iRows.Count(); r++)
        {
        const TRow& row = iRows[r];
        TBool mine = EFalse;
        if (row.iKind == ERowChannel)
            mine = iInfo->iAvatar && *iInfo->iAvatar == aUrl;
        else if (row.iKind == ERowCard)
            {
            const CUiItem* it = NextItem(row.iArg);
            mine = it && (*it->iThumb == aUrl || (it->iAvatar && *it->iAvatar == aUrl));
            }
        if (mine) { iTiles->Invalidate(row.iY, row.iY + row.iH); hit = ETrue; }
        }
    if (hit) Kick();
    }

const CUiItem* CUiWatch::NextItem(TInt aK) const
    {
    if (!iInfo || !iInfo->iNext || aK < 0 || aK >= iInfo->iNext->Count()) return NULL;
    return (*iInfo->iNext)[aK];
    }

// ------------------------------------------------------------------ layout
void CUiWatch::Rebuild()
    {
    TRAPD(err, BuildL());
    if (err != KErrNone) { iRows.Reset(); iTotal = 0; }
    if (iTiles) iTiles->InvalidateAll();
    Kick();
    }

void CUiWatch::MetaLine(TDes& aOut) const
    {
    aOut.Zero();
    if (!iInfo) return;
    if (iInfo->iLoaded && iInfo->iViews && iInfo->iViews->Length())
        {
        aOut.Append(iInfo->iViews->Left(40));
        if (iInfo->iAge && iInfo->iAge->Length()) { aOut.Append(_L("  ")); aOut.Append(iInfo->iAge->Left(40)); }
        }
    else if (iInfo->iItem->iSub->Length()) aOut.Append(iInfo->iItem->iSub->Left(100));
    if (iInfo->iDesc && iInfo->iDesc->Length())
        aOut.Append(iExpanded ? _L("  Show less") : _L("  ...more"));
    }

// "1.26M subscribers" -> "1.26M" (the app shows the number beside the name)
void CUiWatch::SubsShort(TDes& aOut) const
    {
    aOut.Zero();
    if (!iInfo || !iInfo->iSubs) return;
    TPtrC s(*iInfo->iSubs);
    TInt sp = s.Locate(' ');
    aOut.Copy((sp > 0 ? s.Left(sp) : s).Left(aOut.MaxLength()));
    }

// the description, one paragraph per line break, wrapped; returns the lines
TInt CUiWatch::DescLines(TUiPainter& aP, TBool aDraw, TInt y)
    {
    if (!iInfo || !iInfo->iDesc) return 0;
    TPtrC all(iInfo->iDesc->Left(2000));
    TInt w = iSize.iWidth - U(24);
    TInt step = U(18);
    TInt n = 0;
    const TInt KMaxLines = 60;
    while (all.Length() && n < KMaxLines)
        {
        TInt nl = all.Locate('\n');
        TPtrC para = nl >= 0 ? all.Left(nl) : all;
        if (para.Length() == 0) n++;           // an empty line between paragraphs
        else n += aP.Wrap(para, U(12), y + n * step, w, U(13), KUiFg, KMaxLines - n, EFalse, step, aDraw);
        if (nl < 0) break;
        all.Set(all.Mid(nl + 1));
        }
    return n;
    }

void CUiWatch::BuildL()
    {
    iRows.Reset();
    iPills.Reset();
    iTotal = 0;
    if (!iInfo || !iInfo->iItem || !iCanvas) return;
    TUiPainter p(iCanvas->Gc(), iView.Fonts(), iSize.iWidth);
    if (iInfo->iComments) { BuildCommentsL(p); return; }
    TInt w = iSize.iWidth;
    TInt y = 0;
    TRow r;
    // the title, two lines (four with the description open), and the details line
    TInt tl = p.Wrap(*iInfo->iItem->iTitle, 0, 0, w - U(24), U(17), KUiFg, iExpanded ? 4 : 2, ETrue,
                     U(23), EFalse);
    if (tl < 1) tl = 1;
    r.iKind = ERowTitle; r.iY = y; r.iH = U(12) + tl * U(23) + U(26); r.iArg = tl;
    iRows.AppendL(r); y += r.iH;
    if (iExpanded)
        {
        TInt dl = DescLines(p, EFalse, 0);
        r.iKind = ERowDesc; r.iY = y; r.iH = dl * U(18) + U(16); r.iArg = dl;
        iRows.AppendL(r); y += r.iH;
        }
    r.iKind = ERowChannel; r.iY = y; r.iH = U(56); r.iArg = 0;
    iRows.AppendL(r); y += r.iH;
    // the button row: like | dislike, download, background play, save, quality
    r.iKind = ERowPills; r.iY = y; r.iH = U(52); r.iArg = 0;
    iRows.AppendL(r); y += r.iH;
    {
    TInt x = U(12);
    TInt s13 = U(13);
    TPill pl;
    // like + dislike share one pill
    TBuf<24> likes;
    if (iInfo->iLikes && iInfo->iLikes->Length()) likes.Copy(iInfo->iLikes->Left(20));
    else likes.Copy(_L("Like"));
    pl.iBtn = EWBLike; pl.iX = x; pl.iW = U(14) + U(18) + U(6) + p.Width(likes, s13, ETrue) + U(12);
    iPills.AppendL(pl); x += pl.iW;
    pl.iBtn = EWBDislike; pl.iX = x; pl.iW = U(46);
    iPills.AppendL(pl); x += pl.iW + U(8);
    static const TInt KBtns[] = { EWBDownload, EWBListen, EWBSave, EWBQuality, EWBSleep };
    for (TUint i = 0; i < sizeof(KBtns) / sizeof(KBtns[0]); i++)
        {
        TBuf<24> t;
        switch (KBtns[i])
            {
        case EWBDownload: t.Copy(iInfo->iSaved ? _L("Downloaded") : _L("Download")); break;
        case EWBListen: t.Copy(_L("Background play")); break;
        case EWBSave: t.Copy(_L("Save")); break;
        case EWBQuality: t.Copy(_L("Quality")); break;
        default: t.Copy(_L("Sleep timer")); break;
            }
        pl.iBtn = KBtns[i]; pl.iX = x; pl.iW = U(14) + U(18) + U(6) + p.Width(t, s13, ETrue) + U(14);
        iPills.AppendL(pl); x += pl.iW + U(8);
        }
    iPillsW = x - U(8) + U(12);
    iPillScroll.SetMax(Max(0, iPillsW - w));
    }
    r.iKind = ERowComments; r.iY = y; r.iH = U(76); r.iArg = 0;
    iRows.AppendL(r); y += r.iH;
    r.iKind = ERowNextHead; r.iY = y; r.iH = U(48); r.iArg = 0;
    iRows.AppendL(r); y += r.iH;
    TInt n = iInfo->iNext ? iInfo->iNext->Count() : 0;
    TInt card = w * 9 / 16 + U(98);
    for (TInt k = 0; k < n; k++)
        {
        r.iKind = ERowCard; r.iY = y; r.iH = card; r.iArg = k;
        iRows.AppendL(r); y += r.iH;
        }
    if (n == 0)
        {
        r.iKind = ERowMsg; r.iY = y; r.iH = U(56); r.iArg = 0;
        iRows.AppendL(r); y += r.iH;
        }
    iTotal = y + U(16);
    iScroll.SetMax(Max(0, iTotal - ViewH()));
    }

// ------------------------------------------------------------------ the comments
const CUiItem* CUiWatch::CommentItem(TInt aK) const
    {
    if (!iInfo || !iInfo->iCommentList || aK < 0 || aK >= iInfo->iCommentList->Count()) return NULL;
    return (*iInfo->iCommentList)[aK];
    }

// a comment's text, one paragraph per line break, wrapped beside its picture
TInt CUiWatch::CommentLines(TUiPainter& aP, const CUiItem& aIt, TBool aDraw, TInt y)
    {
    TPtrC all(aIt.iTitle->Left(3000));
    TInt x = U(52);
    TInt w = iSize.iWidth - x - U(12);
    TInt step = U(18);
    TInt n = 0;
    while (all.Length() && n < KComMaxLines)
        {
        TInt nl = all.Locate('\n');
        TPtrC para = nl >= 0 ? all.Left(nl) : all;
        if (para.Length() == 0) { if (n > 0) n++; }
        else n += aP.Wrap(para, x, y + n * step, w, U(13), KUiFg, KComMaxLines - n, EFalse, step, aDraw);
        if (nl < 0) break;
        all.Set(all.Mid(nl + 1));
        }
    return Max(1, n);
    }

void CUiWatch::BuildCommentsL(TUiPainter& aP)
    {
    TInt y = 0;
    TRow r;
    r.iKind = ERowComHead; r.iY = y; r.iH = U(56); r.iArg = 0;
    iRows.AppendL(r); y += r.iH;
    TInt n = iInfo->iCommentsState == ELoadOk && iInfo->iCommentList ? iInfo->iCommentList->Count() : 0;
    for (TInt k = 0; k < n; k++)
        {
        const CUiItem* it = CommentItem(k);
        if (!it) continue;
        TInt lines = CommentLines(aP, *it, EFalse, 0);
        r.iKind = ERowComment; r.iY = y; r.iH = U(34) + lines * U(18) + U(14); r.iArg = k;
        iRows.AppendL(r); y += r.iH;
        }
    if (n == 0)
        {
        r.iKind = ERowComMsg; r.iY = y; r.iH = U(72); r.iArg = 0;
        iRows.AppendL(r); y += r.iH;
        }
    iTotal = y + U(16);
    iScroll.SetMax(Max(0, iTotal - ViewH()));
    }

void CUiWatch::PaintComHead(TUiPainter& aP, TInt y)
    {
    TInt w = iSize.iWidth;
    aP.Text(U(12), y + U(16), _L("Comments"), KUiFg, U(16), ETrue);
    if (iInfo->iCommentsState == ELoadOk && iInfo->iCommentsMsg && iInfo->iCommentsMsg->Length())
        {
        TInt tw = aP.Width(_L("Comments"), U(16), ETrue);
        aP.TextFit(U(12) + tw + U(8), y + U(19), *iInfo->iCommentsMsg, KUiSub, U(13), w - U(80) - tw);
        }
    // the close button, round when pressed
    TBool pressed = iDown && iPressAct == EPressBtn && iPressArg == EWBCommentsClose;
    TInt cx = w - U(28), cy = y + U(28);
    if (pressed) aP.Circle(cx, cy, U(20), KPillDown);
    aP.Icon(EIcClose, cx, cy, U(18), KUiFg);
    aP.Rect(0, y + U(56) - 1, w, y + U(56), 0x303030);
    }

void CUiWatch::PaintComment(TUiPainter& aP, const CUiItem& aIt, TInt y)
    {
    TInt w = iSize.iWidth;
    TPtrC nm(*aIt.iArtist);
    if (nm.Length() > 1 && nm[0] == '@') nm.Set(nm.Mid(1));     // the letter of the name, not "@"
    iView.Avatar(aP, aIt.iAvatar, nm, U(12), y + U(12), U(28));
    // "@name . 2 days ago . 12 likes . 3 replies" in grey, then the text
    aP.TextFit(U(52), y + U(12), aIt.iSub->Length() ? *aIt.iSub : *aIt.iArtist, KUiSub, U(12), w - U(64));
    CommentLines(aP, aIt, ETrue, y + U(34));
    }

void CUiWatch::PaintComMsg(TUiPainter& aP, TInt y)
    {
    TInt w = iSize.iWidth;
    switch (iInfo->iCommentsState)
        {
    case ELoadError:
        {
        TPtrC why(iInfo->iCommentsMsg && iInfo->iCommentsMsg->Length() ? TPtrC(*iInfo->iCommentsMsg)
                                                                        : TPtrC(_L("Could not load the comments")));
        aP.TextCentre(w / 2, y + U(14), why, KUiSub, U(13));
        aP.TextCentre(w / 2, y + U(38), _L("Tap to try again"), KUiFg, U(13), ETrue);
        break;
        }
    case ELoadOk:
        aP.TextCentre(w / 2, y + U(24), _L("No comments yet"), KUiSub, U(13));
        break;
    default:
        aP.TextCentre(w / 2, y + U(24), _L("Loading comments"), KUiSub, U(13));
        break;
        }
    }

TInt CUiWatch::RowAt(TInt aContentY) const
    {
    for (TInt i = 0; i < iRows.Count(); i++)
        if (aContentY >= iRows[i].iY && aContentY < iRows[i].iY + iRows[i].iH) return i;
    return -1;
    }

// ------------------------------------------------------------------ painting (tiles)
void CUiWatch::TileBegin(TBool aFetchThumbs)
    {
    iView.BeginThumbScope(aFetchThumbs);
    }

TBool CUiWatch::TileEnd()
    {
    TBool missed = iView.ThumbMissed();
    iView.SetThumbFetch(ETrue);
    return missed;
    }

void CUiWatch::PaintContent(TUiPainter& aP, TInt aY0, TInt aY1)
    {
    aP.Rect(0, aY0, iSize.iWidth, aY1, KUiBg);
    if (!iInfo || !iInfo->iItem) return;
    for (TInt i = 0; i < iRows.Count(); i++)
        {
        const TRow& r = iRows[i];
        if (r.iY + r.iH <= aY0 || r.iY >= aY1) continue;
        switch (r.iKind)
            {
        case ERowTitle: PaintTitle(aP, r.iY); break;
        case ERowDesc: PaintDesc(aP, r.iY); break;
        case ERowChannel: PaintChannel(aP, r.iY); break;
        case ERowPills: break;                        // painted on every frame (it scrolls sideways)
        case ERowComments: PaintComments(aP, r.iY); break;
        case ERowNextHead: PaintNextHead(aP, r.iY); break;
        case ERowCard:
            {
            const CUiItem* it = NextItem(r.iArg);
            if (it) PaintCard(aP, *it, r.iY);
            break;
            }
        case ERowComHead: PaintComHead(aP, r.iY); break;
        case ERowComMsg: PaintComMsg(aP, r.iY); break;
        case ERowComment:
            {
            const CUiItem* it = CommentItem(r.iArg);
            if (it) PaintComment(aP, *it, r.iY);
            break;
            }
        case ERowMsg:
            aP.TextCentre(iSize.iWidth / 2, r.iY + U(18),
                          iInfo->iNextLoading ? _L("Loading up next") : _L("Nothing up next"), KUiSub, U(13));
            break;
        default: break;
            }
        }
    }

void CUiWatch::PaintTitle(TUiPainter& aP, TInt y)
    {
    TInt w = iSize.iWidth;
    TInt ty = y + U(12);
    TInt lines = aP.Wrap(*iInfo->iItem->iTitle, U(12), ty, w - U(24), U(17), KUiFg, iExpanded ? 4 : 2,
                         ETrue, U(23), ETrue);
    if (lines < 1) lines = 1;
    TBuf<200> meta;
    MetaLine(meta);
    // the details in grey, "...more" in white like the app
    TInt my = ty + lines * U(23) + U(4);
    TInt more = iInfo->iDesc && iInfo->iDesc->Length() ? (iExpanded ? 11 : 9) : 0;
    TPtrC head(meta.Left(meta.Length() - more));
    TInt hw = aP.Width(head, U(12));
    TInt room = w - U(24);
    if (more)
        {
        TPtrC tail(meta.Right(more));
        TInt mw = aP.Width(tail, U(12), ETrue);
        aP.TextFit(U(12), my, head, KUiSub, U(12), room - mw);
        aP.Text(U(12) + Min(hw, room - mw), my, tail, KUiFg, U(12), ETrue);
        }
    else aP.TextFit(U(12), my, head, KUiSub, U(12), room);
    }

void CUiWatch::PaintDesc(TUiPainter& aP, TInt y)
    {
    // the description in a slightly lighter box, like the app's expanded panel
    TInt h = 0;
    for (TInt i = 0; i < iRows.Count(); i++) if (iRows[i].iKind == ERowDesc) h = iRows[i].iH;
    aP.RRect(U(8), y, iSize.iWidth - U(8), y + h - U(8), U(12), 0x1C1C1C);
    DescLines(aP, ETrue, y + U(4));
    }

void CUiWatch::SubscribeBox(TInt y, TRect& aBox)
    {
    TInt w = iSize.iWidth;
    TInt bw = iInfo && iInfo->iSubscribed == 1 ? U(108) : U(92);
    aBox = TRect(w - U(12) - bw, y + U(11), w - U(12), y + U(45));
    }

void CUiWatch::PaintChannel(TUiPainter& aP, TInt y)
    {
    TInt d = U(36);
    TPtrC name(iInfo->iChannel ? *iInfo->iChannel : *iInfo->iItem->iArtist);
    iView.Avatar(aP, iInfo->iAvatar, name, U(12), y + (U(56) - d) / 2, d);
    TRect sb;
    SubscribeBox(y, sb);
    TInt x = U(12) + d + U(10);
    TInt room = sb.iTl.iX - U(10) - x;
    TBuf<24> subs;
    SubsShort(subs);
    TInt sw = subs.Length() ? aP.Width(subs, U(12)) + U(8) : 0;
    TInt nw = Min(aP.Width(name, U(14), ETrue), room - sw);
    TInt ty = y + U(56) / 2 - U(10);
    aP.TextFit(x, ty, name, KUiFg, U(14), Max(U(40), nw), ETrue);
    if (subs.Length() && nw + sw <= room) aP.Text(x + nw + U(8), ty + U(2), subs, KUiSub, U(12));
    // Subscribe: white with black text; Subscribed: grey with a bell
    TBool on = iInfo->iSubscribed == 1;
    TBool pressed = iDown && iPressAct == EPressBtn && iPressArg == EWBSubscribe;
    TUint32 bg = on ? (pressed ? KPillDown : KPill) : (pressed ? 0xCCCCCC : 0xF1F1F1);
    aP.RRect(sb.iTl.iX, sb.iTl.iY, sb.iBr.iX, sb.iBr.iY, sb.Height() / 2, bg);
    if (on)
        {
        // a small bell: a dome and its clapper
        TInt cx = sb.iTl.iX + U(18), cy = sb.Center().iY;
        aP.Circle(cx, cy - U(1), U(6), KUiFg);
        aP.Rect(cx - U(7), cy + U(1), cx + U(8), cy + U(4), KUiFg);
        aP.Circle(cx, cy + U(6), U(2), KUiFg);
        aP.Text(sb.iTl.iX + U(30), sb.Center().iY - U(8), _L("Subscribed"), KUiFg, U(13), ETrue);
        }
    else
        aP.TextCentre(sb.Center().iX, sb.Center().iY - U(8), _L("Subscribe"), 0x0F0F0F, U(13), ETrue);
    }

void CUiWatch::PaintPills(TUiPainter& aP, TInt y)
    {
    TInt w = iSize.iWidth;
    aP.Rect(0, y, w, y + U(52), KUiBg);
    TInt off = iPillScroll.Pos();
    TInt h = U(36);
    TInt py = y + (U(52) - h) / 2;
    TInt s13 = U(13);
    for (TInt i = 0; i < iPills.Count(); i++)
        {
        const TPill& pl = iPills[i];
        TInt x1 = pl.iX - off, x2 = x1 + pl.iW;
        if (x2 < 0 || x1 > w) continue;
        TBool pressed = iDown && iPressAct == EPressBtn && iPressArg == pl.iBtn && iPressInPills;
        TUint32 bg = pressed ? KPillDown : KPill;
        TInt cy = py + h / 2;
        switch (pl.iBtn)
            {
        case EWBLike:
            {
            // the left half of the like | dislike pill
            aP.RRect(x1, py, x2 + h / 2, py + h, h / 2, bg);
            TBuf<24> likes;
            if (iInfo->iLikes && iInfo->iLikes->Length()) likes.Copy(iInfo->iLikes->Left(20));
            else likes.Copy(_L("Like"));
            aP.Icon(iInfo->iLike == 1 ? EIcThumbUpOn : EIcThumbUp, x1 + U(14) + U(9), cy, U(18), KUiFg);
            aP.Text(x1 + U(14) + U(18) + U(6), cy - U(8), likes, KUiFg, s13, ETrue);
            break;
            }
        case EWBDislike:
            {
            // the right half: its own background, then the thin divider
            TBool lp = iDown && iPressAct == EPressBtn && iPressArg == EWBLike && iPressInPills;
            aP.RRect(x1 - h / 2, py, x2, py + h, h / 2, bg);
            if (lp) aP.Rect(x1 - h / 2, py, x1, py + h, KPillDown);
            else aP.Rect(x1 - h / 2, py, x1, py + h, KPill);
            aP.Rect(x1, py + U(8), x1 + 1, py + h - U(8), 0x555555);
            aP.Icon(EIcThumbDown, x1 + pl.iW / 2, cy, U(18), KUiFg);
            if (iInfo->iLike == -1)     // disliked: a short line under the thumb
                aP.Rect(x1 + pl.iW / 2 - U(7), cy + U(11), x1 + pl.iW / 2 + U(7), cy + U(13), KUiFg);
            break;
            }
        default:
            {
            aP.RRect(x1, py, x2, py + h, h / 2, bg);
            TInt ic = EIcDl;
            TBuf<24> t;
            switch (pl.iBtn)
                {
            case EWBDownload: ic = EIcDl; t.Copy(iInfo->iSaved ? _L("Downloaded") : _L("Download")); break;
            case EWBListen: ic = EIcPlay; t.Copy(_L("Background play")); break;
            case EWBSave: ic = EIcPlus; t.Copy(_L("Save")); break;
            case EWBQuality: ic = EIcGear; t.Copy(_L("Quality")); break;
            default: ic = EIcPause; t.Copy(_L("Sleep timer")); break;
                }
            aP.Icon(ic, x1 + U(14) + U(9), cy, U(17), KUiFg);
            aP.Text(x1 + U(14) + U(18) + U(6), cy - U(8), t, KUiFg, s13, ETrue);
            break;
            }
            }
        }
    }

void CUiWatch::PaintComments(TUiPainter& aP, TInt y)
    {
    TInt w = iSize.iWidth;
    TBool pressed = iDown && iPressAct == EPressBtn && iPressArg == EWBComments && !iPressInPills;
    aP.RRect(U(12), y + U(6), w - U(12), y + U(70), U(12), pressed ? KPillDown : KPill);
    aP.Text(U(24), y + U(16), _L("Comments"), KUiFg, U(14), ETrue);
    // once loaded: the count beside it and the first comment, like the app
    TBool ok = iInfo->iCommentsState == ELoadOk;
    if (ok && iInfo->iCommentsMsg && iInfo->iCommentsMsg->Length())
        {
        TInt tw = aP.Width(_L("Comments"), U(14), ETrue);
        aP.TextFit(U(24) + tw + U(8), y + U(18), *iInfo->iCommentsMsg, KUiSub, U(12), w - U(60) - tw);
        }
    const CUiItem* first = ok ? CommentItem(0) : NULL;
    if (first)
        {
        TBuf<160> t;
        TPtrC src(first->iTitle->Left(t.MaxLength()));
        for (TInt i = 0; i < src.Length(); i++)
            {
            TText c = src[i];
            t.Append(c == '\n' || c == '\r' ? TText(' ') : c);
            }
        aP.TextFit(U(24), y + U(40), t, KUiFg, U(12), w - U(60));
        }
    else
        aP.TextFit(U(24), y + U(40), _L("Tap to read what people say about this video"), KUiSub, U(12), w - U(60));
    }

void CUiWatch::PaintNextHead(TUiPainter& aP, TInt y)
    {
    TInt w = iSize.iWidth;
    aP.Text(U(12), y + U(14), _L("Up next"), KUiFg, U(16), ETrue);
    // Autoplay and its switch
    TBool on = iInfo->iAutoplay;
    TInt sw = U(36), sh = U(14);
    TInt sx = w - U(12) - sw, sy = y + U(24) - sh / 2;
    aP.RRect(sx, sy, sx + sw, sy + sh, sh / 2, on ? 0x717171 : 0x3A3A3A);
    TInt kx = on ? sx + sw - U(9) : sx + U(9);
    aP.Circle(kx, sy + sh / 2, U(10), on ? 0xFFFFFF : 0xAAAAAA);
    TInt tw = aP.Width(_L("Autoplay"), U(12));
    aP.Text(sx - U(10) - tw, y + U(16), _L("Autoplay"), KUiSub, U(12));
    }

// the same big card as the home feed
void CUiWatch::PaintCard(TUiPainter& aP, const CUiItem& aIt, TInt y)
    {
    TInt w = iSize.iWidth;
    TInt th = w * 9 / 16;
    iView.ArtWide(aP, &aIt, 0, y, w);
    // the length on the corner
    TBuf<24> t;
    if (aIt.iBadge) t.Copy(aIt.iBadge->Left(20));
    else if (aIt.iDurSecs > 0) UiFmtTime(aIt.iDurSecs, t);
    if (t.Length())
        {
        TInt sz = U(12);
        TInt tw = aP.Width(t, sz, ETrue);
        TInt x2 = w - U(8), y2 = y + th - U(8);
        _LIT(KLive, "LIVE");
        aP.RRect(x2 - tw - U(8), y2 - U(18), x2, y2, U(4), t == KLive ? 0xCC0000 : 0x000000);
        aP.Text(x2 - tw - U(4), y2 - U(16), t, 0xFFFFFF, sz, ETrue);
        }
    TInt ty = y + th + U(12);
    TInt d = U(36);
    iView.Avatar(aP, aIt.iAvatar, *aIt.iArtist, U(12), ty, d);
    TInt tx = U(12) + d + U(12);
    TInt tw = w - tx - U(40);
    TInt lines = aP.Wrap(*aIt.iTitle, tx, ty, tw, U(15), KUiFg, 2, EFalse, U(20), ETrue);
    if (lines < 1) lines = 1;
    TBuf<200> sub;
    if (aIt.iSub->Length()) sub.Copy(aIt.iSub->Left(160));
    else if (aIt.iArtist->Length()) sub.Copy(aIt.iArtist->Left(120));
    aP.TextFit(tx, ty + lines * U(20) + U(4), sub, KUiSub, U(12), tw);
    aP.Icon(EIcMore, w - U(20), ty + U(10), U(16), KUiFg);
    }

// ------------------------------------------------------------------ frames
void CUiWatch::Kick()
    {
    iDirty = ETrue;
    if (iHost && iCanvas && iTimer && !iTimer->Running()) iTimer->Start();
    }

void CUiWatch::Render()
    {
    if (!iCanvas || !iTiles) return;
    CFbsBitGc& gc = iCanvas->Gc();
    TUiPainter p(gc, iView.Fonts(), iSize.iWidth);
    TInt scroll = iScroll.Pos();
    iTiles->Blit(gc, scroll, TRect(iSize));
    // the sideways button row over its tile area
    for (TInt i = 0; i < iRows.Count(); i++)
        {
        const TRow& r = iRows[i];
        if (r.iKind != ERowPills) continue;
        TInt sy = r.iY - scroll;
        if (sy + r.iH > 0 && sy < iSize.iHeight) PaintPills(p, sy);
        }
    // the pressed look on a card or the comments box
    if (iDown && iPressAct >= 0 && !iPressInPills && iPressAct != EPressBtn && iPressBox.Height() > 0)
        {
        TRect b(iPressBox);
        b.Move(0, -scroll);
        iView.Veil(gc, b);
        }
    }

void CUiWatch::Frame()
    {
    if (!iHost || !iCanvas) { iTimer->Stop(); return; }
    TInt64 now = UiNowUs();
    TBool moving = iScroll.Step(now);
    if (iPillScroll.Step(now)) moving = ETrue;
    if (iDirty || moving)
        {
        iDirty = EFalse;
        Render();
        iHost->PanelRedraw();
        }
    iView.Thumbs().SetPaused(moving || iDown);
    if (!moving && !iDown && !iDirty)
        {
        // paint the tiles just below the view while nothing moves, then rest
        if (!iTiles->Prerender(iScroll.Pos(), ViewH(), iTotal)) iTimer->Stop();
        }
    }

// ------------------------------------------------------------------ touch
TBool CUiWatch::Hit(const TPoint& aPt, TInt& aRow, TInt& aAct, TInt& aArg, TRect& aBox)
    {
    aAct = -1;
    aArg = 0;
    iPressInPills = EFalse;
    TInt cy = aPt.iY + iScroll.Pos();
    aRow = RowAt(cy);
    if (aRow < 0 || !iInfo) return EFalse;
    const TRow& r = iRows[aRow];
    TInt w = iSize.iWidth;
    aBox = TRect(0, r.iY, w, r.iY + r.iH);
    switch (r.iKind)
        {
    case ERowTitle:
    case ERowDesc:
        aAct = EPressDesc;
        return iInfo->iDesc && iInfo->iDesc->Length() > 0;
    case ERowChannel:
        {
        TRect sb;
        SubscribeBox(r.iY, sb);
        sb.Grow(U(4), U(6));
        aAct = EPressBtn;
        aArg = sb.Contains(TPoint(aPt.iX, cy)) ? EWBSubscribe : EWBChannel;
        return ETrue;
        }
    case ERowPills:
        {
        TInt x = aPt.iX + iPillScroll.Pos();
        for (TInt i = 0; i < iPills.Count(); i++)
            if (x >= iPills[i].iX && x < iPills[i].iX + iPills[i].iW)
                {
                aAct = EPressBtn;
                aArg = iPills[i].iBtn;
                iPressInPills = ETrue;
                return ETrue;
                }
        return EFalse;
        }
    case ERowComments:
        aAct = EPressBtn;
        aArg = EWBComments;
        aBox = TRect(U(12), r.iY + U(6), w - U(12), r.iY + U(70));
        return ETrue;
    case ERowComHead:
        if (aPt.iX < w - U(64)) return EFalse;
        aAct = EPressBtn;
        aArg = EWBCommentsClose;
        return ETrue;
    case ERowComMsg:
        if (iInfo->iCommentsState != ELoadError) return EFalse;
        aAct = EPressBtn;
        aArg = EWBComments;         // try again
        return ETrue;
    case ERowNextHead:
        if (aPt.iX < w / 2) return EFalse;
        aAct = EPressBtn;
        aArg = EWBAutoplay;
        return ETrue;
    case ERowCard:
        {
        TInt th = w * 9 / 16;
        aArg = r.iArg;
        aAct = (aPt.iX >= w - U(44) && cy >= r.iY + th) ? EPressMenu : EPressOpen;
        return ETrue;
        }
    default:
        return EFalse;
        }
    }

void CUiWatch::PanelPointer(TInt aType, const TPoint& aPt)
    {
    TInt64 t = UiNowUs();
    switch (aType)
        {
    case 0:
        {
        iDown = ETrue;
        iDownPt = aPt;
        iDownT = t;
        iDrag = 0;
        iStopped = iScroll.Down(t, aPt.iY);
        if (iPillScroll.Moving()) { iPillScroll.Stop(); iStopped = ETrue; }
        TInt row = -1;
        if (iStopped || !Hit(aPt, row, iPressAct, iPressArg, iPressBox)) iPressAct = -1;
        if (iPressAct >= 0 && row >= 0 && (iRows[row].iKind == ERowChannel || iRows[row].iKind == ERowComments
                                           || iRows[row].iKind == ERowNextHead || iRows[row].iKind == ERowComHead)
            && iTiles)
            iTiles->Invalidate(iRows[row].iY, iRows[row].iY + iRows[row].iH);    // the pressed look
        Kick();
        break;
        }
    case 1:
        {
        if (!iDown) return;
        if (iDrag == 0)
            {
            TInt tx = Abs(aPt.iX - iDownPt.iX);
            TInt ty = Abs(aPt.iY - iDownPt.iY);
            if (tx < U(10) && ty < U(10)) return;
            iDrag = 1;
            if (tx > ty)
                {
                TInt r = RowAt(iDownPt.iY + iScroll.Pos());
                if (r >= 0 && iRows[r].iKind == ERowPills && iPillScroll.Max() > 0)
                    {
                    iDrag = 2;
                    iPillScroll.Down(iDownT, iDownPt.iX);
                    }
                }
            if (iPressAct >= 0 && iTiles) iTiles->InvalidateAll();
            iPressAct = -1;
            }
        if (iDrag == 1) iScroll.Drag(t, aPt.iY);
        else iPillScroll.Drag(t, aPt.iX);
        Kick();
        break;
        }
    default:
        {
        if (!iDown) return;
        iDown = EFalse;
        TInt act = iPressAct, arg = iPressArg;
        TBool wasPressLook = act >= 0;
        iPressAct = -1;
        if (iDrag == 1) iScroll.Up(t, aPt.iY);
        else if (iDrag == 2) iPillScroll.Up(t, aPt.iX);
        if (wasPressLook && iTiles) iTiles->InvalidateAll();
        Kick();
        if (iDrag == 0 && act >= 0) Act(act, arg);
        break;
        }
        }
    }

void CUiWatch::Act(TInt aAct, TInt aArg)
    {
    if (!iInfo || !iInfo->iItem) return;
    switch (aAct)
        {
    case EPressDesc:
        iExpanded = !iExpanded;
        Rebuild();
        break;
    case EPressBtn:
        iView.Model().UiAction(EActWatchBtn, aArg, iInfo->iItem);
        break;
    case EPressOpen:
        {
        const CUiItem* it = NextItem(aArg);
        if (it) iView.Model().UiAction(EActWatchOpen, aArg, it);
        break;
        }
    case EPressMenu:
        {
        const CUiItem* it = NextItem(aArg);
        if (it) iView.Model().Command(ECmdItemMenu, it, 0);
        break;
        }
    default:
        break;
        }
    }
