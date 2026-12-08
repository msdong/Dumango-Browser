/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! TURN over TCP and TLS (RFC 8656, section 3.1).
//!
//! webrtc-rs talks to TURN servers over UDP only, and this helper's sandbox allows nothing else. Networks that let no
//! UDP through to a TURN server, or only to some ports, still let browsers relay through it over TCP or TLS, which the
//! browser's RequestServer connects with its own DNS and certificate settings. A bridge stands in for such a server:
//! webrtc-rs sends its TURN messages to a UDP socket on the loopback address, and the bridge passes each one on as a
//! message of the stream, and each message of the stream back as a datagram.

use std::collections::HashMap;
use std::net::{Ipv4Addr, SocketAddr};
use std::sync::Arc;
use std::sync::atomic::{AtomicU64, Ordering};

use anyhow::Result;
use tokio::net::UdpSocket;
use tokio::sync::mpsc;

use crate::ipc::{Transport, client as Client, send};

/// Messages that wait for the stream to connect. TURN retransmits what is dropped.
const MAX_WAITING_MESSAGES: usize = 16;
/// Messages from the stream that wait for the bridge. Like datagrams, those beyond it are dropped.
const EVENT_QUEUE_CAPACITY: usize = 256;
/// The largest STUN or ChannelData message: a header and 65535 bytes.
const MAX_MESSAGE_SIZE: usize = 65535 + 20;

pub(crate) enum StreamEvent {
    Connected,
    Message(Vec<u8>),
}

/// The streams the renderer has opened for the bridges, by stream id.
#[derive(Default)]
pub(crate) struct TurnStreams {
    next_stream_id: AtomicU64,
    streams: std::sync::Mutex<HashMap<u64, mpsc::Sender<StreamEvent>>>,
}

impl TurnStreams {
    fn streams(&self) -> std::sync::MutexGuard<'_, HashMap<u64, mpsc::Sender<StreamEvent>>> {
        self.streams.lock().unwrap_or_else(|error| error.into_inner())
    }

    fn register(&self) -> (u64, mpsc::Receiver<StreamEvent>) {
        let stream_id = self.next_stream_id.fetch_add(1, Ordering::Relaxed);
        let (sender, receiver) = mpsc::channel(EVENT_QUEUE_CAPACITY);
        self.streams().insert(stream_id, sender);
        (stream_id, receiver)
    }

    pub(crate) fn connected(&self, stream_id: u64) {
        if let Some(sender) = self.streams().get(&stream_id) {
            let _ = sender.try_send(StreamEvent::Connected);
        }
    }

    pub(crate) fn received(&self, stream_id: u64, message: Vec<u8>) {
        if let Some(sender) = self.streams().get(&stream_id) {
            let _ = sender.try_send(StreamEvent::Message(message));
        }
    }

    /// The stream is gone for good; its bridge stops once it has passed on what came before.
    pub(crate) fn closed(&self, stream_id: u64) {
        self.streams().remove(&stream_id);
    }

    pub(crate) fn clear(&self) {
        self.streams().clear();
    }
}

/// RFC 8656, section 7.1: a STUN message of the Allocate method and the request class.
fn is_allocate_request(message: &[u8]) -> bool {
    const ALLOCATE_REQUEST: u16 = 0x0003;
    const MAGIC_COOKIE: [u8; 4] = [0x21, 0x12, 0xA4, 0x42];
    message.len() >= 20 && u16::from_be_bytes([message[0], message[1]]) == ALLOCATE_REQUEST && message[4..8] == MAGIC_COOKIE
}

/// Stops its bridge, and closes its stream, when dropped with the connection it belongs to.
pub(crate) struct TurnBridge {
    task: tokio::task::JoinHandle<()>,
}

impl Drop for TurnBridge {
    fn drop(&mut self) {
        self.task.abort();
    }
}

/// Closes the stream when its bridge stops, however it stops.
struct StreamGuard {
    writer: Arc<Transport>,
    streams: Arc<TurnStreams>,
    stream_id: u64,
    opened: bool,
}

impl Drop for StreamGuard {
    fn drop(&mut self) {
        self.streams.closed(self.stream_id);
        if self.opened {
            let _ = send(
                &self.writer,
                &Client::CloseTurnStream {
                    stream_id: self.stream_id,
                },
            );
        }
    }
}

/// Starts a bridge to the TURN server at host and port, and returns the loopback port webrtc-rs is to send to. The
/// stream is only opened once webrtc-rs sends its first message, as it gathers candidates.
pub(crate) async fn start_bridge(
    writer: Arc<Transport>,
    streams: Arc<TurnStreams>,
    host: String,
    port: u16,
    tls: bool,
) -> Result<(u16, TurnBridge)> {
    let socket = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await?;
    let local_port = socket.local_addr()?.port();
    let (stream_id, events) = streams.register();
    let guard = StreamGuard {
        writer,
        streams,
        stream_id,
        opened: false,
    };
    let task = tokio::spawn(run_bridge(socket, guard, events, host, port, tls));
    Ok((local_port, TurnBridge { task }))
}

async fn run_bridge(
    socket: UdpSocket,
    mut guard: StreamGuard,
    mut events: mpsc::Receiver<StreamEvent>,
    host: String,
    port: u16,
    tls: bool,
) {
    // Only the socket webrtc-rs sends from gets answers, so no other program on this device can use the stream.
    let mut peer: Option<SocketAddr> = None;
    let mut connected = false;
    let mut waiting: Vec<Vec<u8>> = Vec::new();
    let mut buffer = vec![0u8; MAX_MESSAGE_SIZE];
    loop {
        tokio::select! {
            received = socket.recv_from(&mut buffer) => {
                let Ok((size, from)) = received else {
                    return;
                };
                if !from.ip().is_loopback() || peer.is_some_and(|peer| peer != from) {
                    continue;
                }
                // ICE also asks every TURN server for its server reflexive address, from another socket than its TURN
                // client's. Over TCP that address isn't one the peer could send UDP to, so those requests go
                // unanswered, and the bridge waits for the TURN client's first allocation.
                if peer.is_none() && !is_allocate_request(&buffer[..size]) {
                    continue;
                }
                peer = Some(from);
                let message = buffer[..size].to_vec();
                if !guard.opened {
                    guard.opened = true;
                    let open = Client::OpenTurnStream {
                        stream_id: guard.stream_id,
                        host: host.clone().into(),
                        port,
                        tls,
                    };
                    if send(&guard.writer, &open).is_err() {
                        return;
                    }
                }
                if connected {
                    let message = Client::TurnStreamSend {
                        stream_id: guard.stream_id,
                        message,
                    };
                    if send(&guard.writer, &message).is_err() {
                        return;
                    }
                } else if waiting.len() < MAX_WAITING_MESSAGES {
                    waiting.push(message);
                }
            }
            event = events.recv() => match event {
                Some(StreamEvent::Connected) => {
                    connected = true;
                    for message in waiting.drain(..) {
                        let message = Client::TurnStreamSend {
                            stream_id: guard.stream_id,
                            message,
                        };
                        if send(&guard.writer, &message).is_err() {
                            return;
                        }
                    }
                }
                Some(StreamEvent::Message(message)) => {
                    if let Some(peer) = peer {
                        let _ = socket.send_to(&message, peer).await;
                    }
                }
                None => {
                    // The renderer closed the stream, so there is nothing left to close.
                    log::warn!("the TURN stream to {host}:{port} closed");
                    guard.opened = false;
                    return;
                }
            },
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::ipc::{ClientMessage, create_paired_transports, to_string};

    fn stun_message(message_type: u16) -> Vec<u8> {
        let mut message = vec![0u8; 20];
        message[..2].copy_from_slice(&message_type.to_be_bytes());
        message[4..8].copy_from_slice(&[0x21, 0x12, 0xA4, 0x42]);
        message
    }

    fn next_message(renderer: &Transport) -> ClientMessage {
        let (bytes, attachments) = renderer.receive().expect("the bridge hung up").into_parts();
        ClientMessage::decode(bytes.as_ref(), attachments).expect("a message for the renderer")
    }

    #[tokio::test(flavor = "multi_thread")]
    async fn the_bridge_carries_turn_messages_both_ways() {
        let (writer, renderer) = create_paired_transports().unwrap();
        // The service keeps its end open for as long as it runs.
        let writer = Arc::new(writer);
        let streams = Arc::new(TurnStreams::default());
        let (port, bridge) = start_bridge(writer.clone(), streams.clone(), "turn.example".to_owned(), 443, true)
            .await
            .unwrap();
        let renderer = Arc::new(renderer);

        let socket = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await.unwrap();
        socket.connect((Ipv4Addr::LOCALHOST, port)).await.unwrap();
        // A binding request, as ICE sends for a server reflexive address, opens nothing.
        let binding = stun_message(0x0001);
        socket.send(&binding).await.unwrap();
        let first = stun_message(0x0003);
        let second = [stun_message(0x0003), b"more".to_vec()].concat();
        // Another socket can't take the bridge over once the TURN client has it.
        let other = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await.unwrap();
        other.connect((Ipv4Addr::LOCALHOST, port)).await.unwrap();
        socket.send(&first).await.unwrap();
        tokio::time::sleep(std::time::Duration::from_millis(50)).await;
        other.send(&stun_message(0x0003)).await.unwrap();
        socket.send(&second).await.unwrap();

        // The stream opens with the first allocation, which waits for it with the next.
        let reader = renderer.clone();
        let opened = tokio::task::spawn_blocking(move || next_message(&reader)).await.unwrap();
        let ClientMessage::OpenTurnStream(open) = opened else {
            panic!("expected the stream to open");
        };
        assert_eq!(to_string(open.host), "turn.example");
        assert_eq!((open.port, open.tls), (443, true));

        // Wait until the bridge has read both datagrams before the stream connects.
        tokio::time::sleep(std::time::Duration::from_millis(100)).await;
        streams.connected(open.stream_id);
        for expected in [&first[..], &second[..]] {
            let reader = renderer.clone();
            let ClientMessage::TurnStreamSend(sent) = tokio::task::spawn_blocking(move || next_message(&reader))
                .await
                .unwrap()
            else {
                panic!("expected a message for the stream");
            };
            assert_eq!(sent.stream_id, open.stream_id);
            assert_eq!(sent.message, expected);
        }

        streams.received(open.stream_id, b"answer".to_vec());
        let mut buffer = [0u8; 64];
        let size = tokio::time::timeout(std::time::Duration::from_secs(5), socket.recv(&mut buffer))
            .await
            .unwrap()
            .unwrap();
        assert_eq!(&buffer[..size], b"answer");

        // Closing the connection closes its stream.
        drop(bridge);
        let reader = renderer.clone();
        let ClientMessage::CloseTurnStream(closed) = tokio::task::spawn_blocking(move || next_message(&reader))
            .await
            .unwrap()
        else {
            panic!("expected the stream to close");
        };
        assert_eq!(closed.stream_id, open.stream_id);
        assert!(streams.streams().is_empty());
    }
}
