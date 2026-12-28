//! The files of the game, which are all that it can load: a film is alone, and a bundle has its own files.

use std::borrow::Cow;
use std::io::{Error as IoError, ErrorKind};
use std::path::{Path, PathBuf};
use std::rc::Rc;
use std::time::Duration;

use anyhow::{Context, Result};
use async_channel::{Receiver, Sender};
use ruffle_core::backend::navigator::{
    ErrorResponse, NavigationMethod, NavigatorBackend, NullSpawner, OwnedFuture, Request,
    SuccessResponse, async_return, create_fetch_error,
};
use ruffle_core::indexmap::IndexMap;
use ruffle_core::loader::Error;
use ruffle_core::socket::{ConnectionState, SocketAction, SocketHandle};
use ruffle_frontend_utils::bundle::Bundle;
use ruffle_frontend_utils::bundle::BundleError;
use ruffle_frontend_utils::bundle::source::BundleSourceError;
use ruffle_frontend_utils::player_options::PlayerOptions;
use url::{ParseError, Url};

/// Where a game believes to be. Its saves are named after it, so it is the same for every film.
pub const ADDRESS: &str = "file:///game.swf";

pub enum Content {
    Film(PathBuf),
    Bundle(Box<Bundle>),
}

impl Content {
    pub fn open(path: &Path) -> Result<Self> {
        match Bundle::from_path(path) {
            Ok(bundle) => Ok(Self::Bundle(Box::new(bundle))),
            Err(BundleError::InvalidSource(BundleSourceError::UnknownSource)) => {
                Ok(Self::Film(path.to_owned()))
            }
            Err(error) => Err(error).context("the bundle cannot be opened"),
        }
    }

    pub fn first_film(&self) -> Result<Url> {
        match self {
            Self::Film(_) => Ok(Url::parse(ADDRESS)?),
            Self::Bundle(bundle) => Ok(bundle.information().url.clone()),
        }
    }

    pub fn options(&self) -> PlayerOptions {
        match self {
            Self::Film(_) => PlayerOptions::default(),
            Self::Bundle(bundle) => bundle.information().player.clone(),
        }
    }

    fn read(&self, url: &Url) -> std::io::Result<Vec<u8>> {
        if url.scheme() != "file" {
            return Err(IoError::new(
                ErrorKind::NotFound,
                "only its own files are there",
            ));
        }
        match self {
            Self::Film(path) if url.as_str() == ADDRESS => std::fs::read(path),
            Self::Film(_) => Err(ErrorKind::NotFound.into()),
            Self::Bundle(bundle) => {
                let path = urlencoding::decode(url.path()).map_err(IoError::other)?;
                bundle.source().read_content(&path)
            }
        }
    }
}

pub struct Navigator {
    content: Rc<Content>,
    base: Url,
    spawner: NullSpawner,
}

impl Navigator {
    pub fn new(content: Rc<Content>, base: Url, spawner: NullSpawner) -> Self {
        Self {
            content,
            base,
            spawner,
        }
    }
}

impl NavigatorBackend for Navigator {
    fn navigate_to_url(
        &self,
        _url: &str,
        _target: &str,
        _vars_method: Option<(NavigationMethod, IndexMap<String, String>)>,
    ) {
    }

    fn fetch(&self, request: Request) -> OwnedFuture<Box<dyn SuccessResponse>, ErrorResponse> {
        let mut url = match self.resolve_url(request.url()) {
            Ok(url) => url,
            Err(error) => return async_return(Err(create_fetch_error(request.url(), error))),
        };
        // Why: games ask for files with a number behind them so that no browser keeps them.
        url.set_query(None);
        url.set_fragment(None);
        let read = self.content.read(&url);
        async_return(match read {
            Ok(data) => Ok(Box::new(File {
                url: url.into(),
                data: Some(data),
            }) as Box<dyn SuccessResponse>),
            Err(error) => Err(ErrorResponse {
                error: Error::FetchError(format!("{url}: {error}")),
                url: url.into(),
            }),
        })
    }

    fn resolve_url(&self, url: &str) -> Result<Url, ParseError> {
        self.base.join(url)
    }

    fn spawn_future(&mut self, future: OwnedFuture<(), Error>) {
        self.spawner.spawn_local(future);
    }

    fn pre_process_url(&self, url: Url) -> Url {
        url
    }

    fn connect_socket(
        &mut self,
        _host: String,
        _port: u16,
        _timeout: Duration,
        handle: SocketHandle,
        _receiver: Receiver<Vec<u8>>,
        sender: Sender<SocketAction>,
    ) {
        // A closed channel means that the game does not wait for the answer any more.
        let _ = sender.try_send(SocketAction::Connect(handle, ConnectionState::Failed));
    }
}

struct File {
    url: String,
    data: Option<Vec<u8>>,
}

impl SuccessResponse for File {
    fn url(&self) -> Cow<'_, str> {
        Cow::Borrowed(&self.url)
    }

    fn set_url(&mut self, url: String) {
        self.url = url;
    }

    fn body(mut self: Box<Self>) -> OwnedFuture<Vec<u8>, Error> {
        async_return(Ok(self.data.take().unwrap_or_default()))
    }

    fn text_encoding(&self) -> Option<&'static ruffle_core::swf::Encoding> {
        None
    }

    fn status(&self) -> u16 {
        // As Ruffle has it for files.
        0
    }

    fn redirected(&self) -> bool {
        false
    }

    fn next_chunk(&mut self) -> OwnedFuture<Option<Vec<u8>>, Error> {
        async_return(Ok(self.data.take()))
    }

    fn expected_length(&self) -> Result<Option<u64>, Error> {
        Ok(self.data.as_ref().map(|data| data.len() as u64))
    }
}
