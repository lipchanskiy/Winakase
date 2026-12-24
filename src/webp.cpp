// WebP pictures for Qt, read by Windows' own codec (WIC): Qt keeps its own in a module apart.
// Omarchy's wallpapers are WebP.

#include <windows.h>

#include <wincodec.h>
#include <wrl/client.h>

#include <QImage>
#include <QImageIOHandler>
#include <QImageIOPlugin>
#include <QVariant>

#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

class WebpHandler : public QImageIOHandler {
public:
  static bool recognizes(QIODevice* device) {
    const QByteArray head = device ? device->peek(12) : QByteArray();
    return head.size() == 12 && head.startsWith("RIFF") && head.endsWith("WEBP");
  }
  bool canRead() const override { return !mFrame && recognizes(device()); }
  bool supportsOption(ImageOption option) const override { return option == Size || option == ScaledSize; }
  void setOption(ImageOption option, const QVariant& value) override {
    if (option == ScaledSize) mScaled = value.toSize();
  }
  QVariant option(ImageOption option) const override {
    if (option == ScaledSize) return mScaled;
    return option == Size && const_cast<WebpHandler*>(this)->open() ? QVariant(mSize) : QVariant();
  }
  bool read(QImage* image) override {
    if (mDone || !open()) return false;
    mDone = true;
    ComPtr<IWICBitmapSource> from = mFrame;
    const QSize size = mScaled.isValid() && !mScaled.isEmpty() ? mScaled : mSize;
    if (size != mSize) {
      ComPtr<IWICBitmapScaler> scaler;
      if (FAILED(mFactory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(from.Get(), UINT(size.width()), UINT(size.height()), WICBitmapInterpolationModeFant))) return false;
      from = scaler;
    }
    ComPtr<IWICBitmapSource> pixels;
    if (FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, from.Get(), &pixels))) return false;
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    if (out.isNull() || FAILED(pixels->CopyPixels(nullptr, UINT(out.bytesPerLine()), UINT(out.sizeInBytes()), out.bits()))) return false;
    *image = std::move(out);
    return true;
  }
  ~WebpHandler() override {
    mFrame.Reset();
    mDecoder.Reset();
    mStream.Reset();
    mFactory.Reset();
    if (mCom) CoUninitialize();
  }

private:
  bool open() {
    if (mFrame) return true;
    if (!recognizes(device())) return false;
    mCom = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); // pictures load on threads of Qt's
    mBytes = device()->readAll();
    UINT width = 0, height = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&mFactory))) || FAILED(mFactory->CreateStream(&mStream)) ||
        FAILED(mStream->InitializeFromMemory(reinterpret_cast<BYTE*>(mBytes.data()), DWORD(mBytes.size()))) ||
        FAILED(mFactory->CreateDecoderFromStream(mStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &mDecoder)) || FAILED(mDecoder->GetFrame(0, &mFrame)) ||
        FAILED(mFrame->GetSize(&width, &height))) {
      mFrame.Reset();
      return false;
    }
    mSize = QSize(int(width), int(height));
    return true;
  }

  QByteArray mBytes; // the stream reads from it
  ComPtr<IWICImagingFactory> mFactory;
  ComPtr<IWICStream> mStream;
  ComPtr<IWICBitmapDecoder> mDecoder;
  ComPtr<IWICBitmapFrameDecode> mFrame;
  QSize mSize, mScaled;
  bool mCom = false, mDone = false;
};

} // namespace

class WebpPlugin : public QImageIOPlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QImageIOHandlerFactoryInterface" FILE "webp.json")
public:
  Capabilities capabilities(QIODevice* device, const QByteArray& format) const override {
    if (format == "webp") return CanRead;
    return format.isEmpty() && WebpHandler::recognizes(device) ? CanRead : Capabilities();
  }
  QImageIOHandler* create(QIODevice* device, const QByteArray& format) const override {
    auto* handler = new WebpHandler;
    handler->setDevice(device);
    handler->setFormat(format.isEmpty() ? QByteArray("webp") : format);
    return handler;
  }
};

#include "webp.moc"
