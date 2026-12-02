import 'dart:typed_data';

/// Encodes raw little-endian 16-bit signed PCM bytes into a RIFF/WAVE payload.
Uint8List buildWavBytes({
  required Uint8List pcmBytes,
  required int sampleRate,
  required int numChannels,
}) {
  const headerSize = 44;
  const bitsPerSample = 16;
  final bytesPerSample = bitsPerSample ~/ 8;
  final byteRate = sampleRate * numChannels * bytesPerSample;
  final blockAlign = numChannels * bytesPerSample;
  final data = Uint8List(headerSize + pcmBytes.length);
  final view = ByteData.view(data.buffer);
  _writeAscii(view, 0, 'RIFF');
  view.setUint32(4, data.length - 8, Endian.little);
  _writeAscii(view, 8, 'WAVE');
  _writeAscii(view, 12, 'fmt ');
  view.setUint32(16, 16, Endian.little);
  view.setUint16(20, 1, Endian.little);
  view.setUint16(22, numChannels, Endian.little);
  view.setUint32(24, sampleRate, Endian.little);
  view.setUint32(28, byteRate, Endian.little);
  view.setUint16(32, blockAlign, Endian.little);
  view.setUint16(34, bitsPerSample, Endian.little);
  _writeAscii(view, 36, 'data');
  view.setUint32(40, pcmBytes.length, Endian.little);
  data.setRange(headerSize, data.length, pcmBytes);
  return data;
}

void _writeAscii(ByteData view, int offset, String value) {
  for (var i = 0; i < value.length; i++) {
    view.setUint8(offset + i, value.codeUnitAt(i));
  }
}
