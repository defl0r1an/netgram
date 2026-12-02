// Device enrollment is adapted from usque cmd/register.go (MIT).
package main

import (
	"bytes"
	"encoding/base64"
	"encoding/json"
	"errors"
	"io"
	"log"
	"net"
	"net/netip"
	"os"
	"strconv"

	"github.com/Diniboy1123/usque/api"
	"github.com/Diniboy1123/usque/cmd"
	"github.com/Diniboy1123/usque/config"
	"github.com/Diniboy1123/usque/internal"
)

// This entry point replaces the upstream CLI in the netgram build.
// The parent supplies one request over stdin and owns the process lifetime.
type request struct {
	Operation string         `json:"operation"`
	Account   *config.Config `json:"account"`
	Port      uint16         `json:"port"`
	User      string         `json:"user"`
	Password  string         `json:"password"`
	HTTP2     bool           `json:"http2"`
	AcceptTOS bool           `json:"accept_tos"`
}

func enroll() error {
	device, err := api.Register(internal.DefaultModel, internal.DefaultLocale, "", true)
	if err != nil {
		return err
	}
	private, public, err := internal.GenerateEcKeyPair()
	if err != nil {
		return err
	}
	result, err := api.EnrollKey(device.ID, device.Token, public, "netgram")
	if err != nil {
		return err
	}
	if len(result.Config.Peers) == 0 {
		return errors.New("missing peer")
	}
	peer := result.Config.Peers[0]
	v4, _, err := net.SplitHostPort(peer.Endpoint.V4)
	if err != nil {
		return err
	}
	v6, _, err := net.SplitHostPort(peer.Endpoint.V6)
	if err != nil {
		return err
	}
	account := config.Config{
		PrivateKey: base64.StdEncoding.EncodeToString(private), EndpointPubKey: peer.PublicKey,
		EndpointV4: v4, EndpointV6: v6, EndpointH2V4: config.DefaultEndpointH2V4,
		EndpointH2V6: config.DefaultEndpointH2V6, IPv4: result.Config.Interface.Addresses.V4,
		IPv6: result.Config.Interface.Addresses.V6, ID: result.ID, AccessToken: device.Token,
	}
	config.AppConfig = account
	if _, err := account.GetEcEndpointPublicKey(); err != nil {
		return err
	}
	return json.NewEncoder(os.Stdout).Encode(account)
}

func run() error {
	input, err := io.ReadAll(io.LimitReader(os.Stdin, 65537))
	if err != nil || len(input) > 65536 || !json.Valid(input) {
		return errors.New("invalid request")
	}
	var r request
	decoder := json.NewDecoder(bytes.NewReader(input))
	decoder.DisallowUnknownFields()
	if err := decoder.Decode(&r); err != nil {
		return err
	}
	if r.Operation == "register" && r.AcceptTOS && r.Account == nil {
		return enroll()
	}
	if r.Operation != "connect" || r.Account == nil || r.Port == 0 ||
		len(r.User) < 16 || len(r.Password) < 32 {
		return errors.New("invalid tunnel request")
	}
	config.AppConfig = *r.Account
	if _, err := config.AppConfig.GetEcEndpointPublicKey(); err != nil {
		return err
	}
	if _, err := config.AppConfig.GetEcPrivateKey(); err != nil {
		return err
	}
	if _, err := netip.ParseAddr(config.AppConfig.IPv4); err != nil {
		return err
	}
	config.ConfigLoaded = true
	// Cobra gets an in-memory argument list. Secrets never enter the OS command line.
	args := []string{"socks", "--config=", "--bind=127.0.0.1",
		"--port", strconv.Itoa(int(r.Port)), "--username", r.User,
		"--password", r.Password, "--always-reconnect"}
	if r.HTTP2 {
		args = append(args, "--http2")
	}
	os.Args = append([]string{"netgram-warp"}, args...)
	return cmd.Execute()
}

func main() {
	log.SetOutput(io.Discard)
	if len(os.Args) != 1 || run() != nil {
		os.Exit(1)
	}
}
