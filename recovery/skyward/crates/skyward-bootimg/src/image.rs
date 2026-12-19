use abootimg_oxide::{binrw::io::Cursor, Header};
use anyhow::{anyhow, Context, Result};
use sha1::{Digest, Sha1};
use std::fs;
use std::path::Path;

/// A boot image split into its header, kernel, ramdisk and second-stage
/// loader. Header versions 0 through 4 are understood: the old MTK layout
/// (version 0, page size 2048) is what nikel uses.
pub struct BootImage {
    pub header: Header,
    pub kernel: Vec<u8>,
    pub ramdisk: Vec<u8>,
    /// The second-stage bootloader, if the image has one.
    pub second: Vec<u8>,
}

fn section(bytes: &[u8], at: usize, len: u32, what: &str) -> Result<Vec<u8>> {
    let end = at + len as usize;
    bytes.get(at..end).map(<[u8]>::to_vec).ok_or_else(|| anyhow!("{what} runs past the end of the image"))
}

impl BootImage {
    pub fn read(path: &Path) -> Result<Self> {
        let bytes = fs::read(path).with_context(|| format!("read {}", path.display()))?;
        BootImage::parse(&bytes).with_context(|| format!("read {}", path.display()))
    }

    /// The image `bytes` hold, as a partition holds it: the image, then
    /// whatever fills the partition after it.
    pub fn parse(bytes: &[u8]) -> Result<Self> {
        let header = Header::parse(&mut Cursor::new(bytes)).context("header")?;
        let kernel = section(bytes, header.kernel_position(), header.kernel_size(), "kernel")?;
        let ramdisk = section(bytes, header.ramdisk_position(), header.ramdisk_size(), "ramdisk")?;
        let second = match &header {
            Header::V0(h) => section(bytes, h.second_bootloader_position(), h.second_bootloader_size, "second bootloader")?,
            Header::V3(_) => Vec::new(),
        };
        Ok(BootImage { header, kernel, ramdisk, second })
    }

    /// The image with sizes taken from its parts. A version 4 header keeps its
    /// version but carries no boot signature; unlocked bootloaders do not ask
    /// for one. A version 0 header has its SHA-1 ID recomputed, as the old
    /// MTK bootloader expects.
    pub fn to_bytes(&self) -> Result<Vec<u8>> {
        let mut header = self.header.clone();
        let page = header.page_size();
        let mut out = Vec::new();
        match &mut header {
            Header::V0(h) => {
                h.kernel_size = u32::try_from(self.kernel.len()).context("kernel size")?;
                h.ramdisk_size = u32::try_from(self.ramdisk.len()).context("ramdisk size")?;
                h.second_bootloader_size = u32::try_from(self.second.len()).context("second bootloader size")?;
                let mut hasher = Sha1::new();
                for part in [&self.kernel, &self.ramdisk, &self.second] {
                    hasher.update(part);
                }
                for part in [&self.kernel, &self.ramdisk, &self.second] {
                    hasher.update(u32::try_from(part.len()).context("section size")?.to_le_bytes());
                }
                let digest = hasher.finalize();
                h.hash_digest = [0; 32];
                h.hash_digest[..digest.len()].copy_from_slice(&digest);
            }
            Header::V3(h) => {
                h.kernel_size = u32::try_from(self.kernel.len()).context("kernel size")?;
                h.ramdisk_size = u32::try_from(self.ramdisk.len()).context("ramdisk size")?;
                h.v4_signature_size = h.v4_signature_size.map(|_| 0);
            }
        }
        header.write(&mut out).context("write header")?;
        pad(&mut out, page);
        out.extend_from_slice(&self.kernel);
        pad(&mut out, page);
        out.extend_from_slice(&self.ramdisk);
        pad(&mut out, page);
        out.extend_from_slice(&self.second);
        pad(&mut out, page);
        Ok(out)
    }
}

fn pad(out: &mut Vec<u8>, page: usize) {
    if page == 0 {
        return;
    }
    out.resize(out.len().div_ceil(page) * page, 0);
}
